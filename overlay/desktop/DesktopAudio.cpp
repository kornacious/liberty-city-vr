#include "DesktopAudio.h"
#include "NativeAudioOutput.h"
#include "NativeStreamMixer.h"
#include "QuestAudioDsp.h"
#include "platform_android.h"
#include <SDL3/SDL.h>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/channel_layout.h>
}
#include <array>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdio>
namespace {
constexpr unsigned Rate = NativeStreamMixer::kOutputRate;

struct Decoder {
  AVFormatContext *format=nullptr;AVCodecContext *codec=nullptr;SwrContext *resampler=nullptr;
  AVFrame *frame=nullptr;AVPacket *packet=nullptr;int track=-1;bool draining=false,encrypted=false;
  SDL_IOStream *input=nullptr;AVIOContext *io=nullptr;
  ~Decoder(){av_packet_free(&packet);av_frame_free(&frame);swr_free(&resampler);avcodec_free_context(&codec);avformat_close_input(&format);if(io)av_freep(&io->buffer);avio_context_free(&io);if(input)SDL_CloseIO(input);}
  static int Read(void *context,uint8_t *out,int size){auto &d=*static_cast<Decoder*>(context);size_t count=SDL_ReadIO(d.input,out,size_t(size));if(d.encrypted)for(size_t i=0;i<count;++i)out[i]^=0x22;return count?int(count):AVERROR_EOF;}
  static int64_t SeekFile(void *context,int64_t offset,int whence){auto &d=*static_cast<Decoder*>(context);if(whence&AVSEEK_SIZE)return SDL_GetIOSize(d.input);return SDL_SeekIO(d.input,offset,SDL_IOWhence(whence&~AVSEEK_FORCE));}
  bool Open(const char *path) {
    // Only local files enter this backend; network protocols are disabled in the build.
    std::string extension=std::filesystem::u8path(path).extension().u8string();for(char &c:extension)if(c>='A'&&c<='Z')c+=32;encrypted=extension==".adf";
    input=SDL_IOFromFile(path,"rb");if(!input)return false;
    auto buffer=static_cast<uint8_t*>(av_malloc(32768));if(!buffer)return false;
    io=avio_alloc_context(buffer,32768,0,this,Read,nullptr,SeekFile);if(!io){av_free(buffer);return false;}
    format=avformat_alloc_context();if(!format)return false;format->pb=io;format->flags|=AVFMT_FLAG_CUSTOM_IO;
    if(avformat_open_input(&format,nullptr,nullptr,nullptr)<0 || avformat_find_stream_info(format,nullptr)<0)return false;
    track=av_find_best_stream(format,AVMEDIA_TYPE_AUDIO,-1,-1,nullptr,0);if(track<0)return false;
    auto parameters=format->streams[track]->codecpar;auto decoder=avcodec_find_decoder(parameters->codec_id);
    if(!decoder)return false;codec=avcodec_alloc_context3(decoder);
    if(!codec || avcodec_parameters_to_context(codec,parameters)<0 || avcodec_open2(codec,decoder,nullptr)<0)return false;
    AVChannelLayout stereo=AV_CHANNEL_LAYOUT_STEREO;
    if(swr_alloc_set_opts2(&resampler,&stereo,AV_SAMPLE_FMT_FLT,Rate,&codec->ch_layout,codec->sample_fmt,codec->sample_rate,0,nullptr)<0 || swr_init(resampler)<0)return false;
    frame=av_frame_alloc();packet=av_packet_alloc();return frame && packet;
  }
  int Duration()const {return format && format->duration>0?int(std::min<int64_t>(INT32_MAX,format->duration/1000)):0;}
  bool Seek(int ms){auto stream=format->streams[track];auto target=av_rescale_q(int64_t(ms)*1000,AV_TIME_BASE_Q,stream->time_base)+(stream->start_time==AV_NOPTS_VALUE?0:stream->start_time);if(av_seek_frame(format,track,target,AVSEEK_FLAG_BACKWARD)<0)return false;avcodec_flush_buffers(codec);swr_close(resampler);swr_init(resampler);draining=false;return true;}
  // Return a decoded frame, draining delayed codec data at EOF.
  bool Next(){for(;;){int result=avcodec_receive_frame(codec,frame);if(result==0)return true;if(result==AVERROR_EOF)return false;if(result!=AVERROR(EAGAIN))return false;if(draining)return false;
    while((result=av_read_frame(format,packet))>=0){if(packet->stream_index==track){result=avcodec_send_packet(codec,packet);av_packet_unref(packet);break;}av_packet_unref(packet);}
    if(result<0){avcodec_send_packet(codec,nullptr);draining=true;}
  }}
};

// FFmpeg producer pushing 48 kHz stereo float frames directly into the shared
// NativeStreamMixer::Global() SPSC ring so Desktop PCVR shares identical
// single-pass soft-clipping, per-sample dialogue ducking, Goertzel EQ, HRTF
// spatial car radio, and stereo sub-bass haptics with Android/Quest.
struct StreamWorker {
  int slotIndex = 0;
  Decoder decoder;
  std::thread worker;
  std::atomic<bool> stop{false};
  int duration = 0, startMs = 0;

  ~StreamWorker() {
    stop.store(true, std::memory_order_release);
    if(worker.joinable()) worker.join();
  }

  void Run() {
    auto &slot = NativeStreamMixer::Global().Slot(slotIndex);
    std::vector<float> pcm;
    if(startMs > 0 && !decoder.Seek(startMs)) {
      if(!stop.load(std::memory_order_acquire))
        slot.eof.store(true, std::memory_order_release);
      return;
    }
    int64_t skipUntil = int64_t(startMs) * Rate / 1000;
    do {
      bool produced = false;
      while(!stop.load(std::memory_order_acquire) && decoder.Next()) {
        auto *f = decoder.frame;
        int frames = int(av_rescale_rnd(swr_get_delay(decoder.resampler, decoder.codec->sample_rate) + f->nb_samples, Rate, decoder.codec->sample_rate, AV_ROUND_UP));
        pcm.resize(size_t(frames) * 2u);
        uint8_t *output = reinterpret_cast<uint8_t*>(pcm.data());
        frames = swr_convert(decoder.resampler, &output, frames, const_cast<const uint8_t**>(f->extended_data), f->nb_samples);
        if(frames < 0) { stop.store(true, std::memory_order_release); break; }
        int skip = 0;
        if(skipUntil > 0 && f->best_effort_timestamp != AV_NOPTS_VALUE) {
          auto at = av_rescale_q(f->best_effort_timestamp, decoder.format->streams[decoder.track]->time_base, AVRational{1, int(Rate)});
          skip = int(std::clamp<int64_t>(skipUntil - at, 0, frames));
          if(skip < frames) skipUntil = 0;
        }
        if(frames > skip) {
          produced = true;
          if(!slot.PushFrames(pcm.data() + size_t(skip) * 2u, frames - skip, stop))
            break;
        }
      }
      // Drain the resampler too, so the last fractional-rate samples survive EOF.
      pcm.resize(8192);
      while(!stop.load(std::memory_order_acquire)) {
        uint8_t *out = reinterpret_cast<uint8_t*>(pcm.data());
        int frames = swr_convert(decoder.resampler, &out, 4096, nullptr, 0);
        if(frames <= 0) break;
        produced = true;
        if(!slot.PushFrames(pcm.data(), frames, stop))
          break;
      }
      if(!stop.load(std::memory_order_acquire) && produced &&
         slot.loop.load(std::memory_order_relaxed) && decoder.Seek(0)) {
        skipUntil = 0;
        continue;
      }
      break;
    } while(!stop.load(std::memory_order_acquire));
    if(!stop.load(std::memory_order_acquire))
      slot.eof.store(true, std::memory_order_release);
  }
};

SDL_AudioStream *output=nullptr;SDL_AudioDeviceID device=0;
SDL_AudioStream *micStream=nullptr;
std::mutex micMutex;
std::atomic<bool> micActive{false};
std::atomic<NativeAudioOutput::Callback> sfx{nullptr};
std::atomic<void*> sfxUser{nullptr};
std::array<std::unique_ptr<StreamWorker>, NativeStreamMixer::kSlotCount> workers;
std::mutex workerMutex;
std::string preference,preferenceFile,status="Audio not initialized";
bool initialized=false,audioReady=false;
std::atomic<uint64_t> maxCallbackUs{0};

void SDLCALL Mix(void*,SDL_AudioStream *stream,int additional,int) {
  auto begin=std::chrono::steady_clock::now();
  std::array<int16_t,2048> outPcm{};
  std::array<int32_t,2048> fallbackBus{};
  NativeAudioOutput::Callback cb = sfx.load(std::memory_order_acquire);
  void *user = sfxUser.load(std::memory_order_relaxed);
  auto &mixer = NativeStreamMixer::Global();
  for(int remain=(additional+3)/4;remain>0;){
    int count=std::min(remain,1024);
    std::fill_n(outPcm.data(),count*2,int16_t(0));
    // Single unified mix pass: sampman_android::audioCallback mixes HRTF SFX,
    // FDN room reverb, NativeStreamMixer streams (radio/dialogue/LovePad),
    // HRTF spatial car radio, single soft-knee master limiter, and stereo
    // sub-bass audio-haptics with zero double soft-clipping.
    const uint64_t epochBefore = mixer.MixEpoch();
    if(cb) cb(user,outPcm.data(),count);
    if(mixer.MixEpoch() == epochBefore){
      // Standalone host tests (e.g. desktop-audio-tests) install a stub SFX
      // callback that doesn't drive NativeStreamMixer; mix streams here once.
      for(int k = 0; k < count * 2; ++k)
        fallbackBus[size_t(k)] = int32_t(outPcm[size_t(k)]);
      mixer.MixIntoBus(fallbackBus.data(), count, false);
      for(int k = 0; k < count * 2; ++k)
        outPcm[size_t(k)] = QuestAudioDsp::SoftClipSample(fallbackBus[size_t(k)]);
    }
    SDL_PutAudioStreamData(stream,outPcm.data(),count*4);
    remain-=count;
  }
  auto us=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count());
  auto old=maxCallbackUs.load(std::memory_order_relaxed);
  while(us>old && !maxCallbackUs.compare_exchange_weak(old,us,std::memory_order_relaxed)){}
}

void CloseOutput(){if(output){SDL_DestroyAudioStream(output);output=nullptr;}if(device){SDL_CloseAudioDevice(device);device=0;}}
bool OpenOutput(){SDL_AudioDeviceID physical=SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
  if(!preference.empty()){int count=0;auto ids=SDL_GetAudioPlaybackDevices(&count);bool found=false;for(int i=0;i<count;++i){auto name=SDL_GetAudioDeviceName(ids[i]);if(name && preference==name){physical=ids[i];found=true;break;}}SDL_free(ids);if(!found)status="Selected output unavailable; using system default";else status="Selected audio output active";}else status="System default audio output";
  SDL_AudioSpec spec{SDL_AUDIO_S16,2,int(Rate)};auto next=SDL_OpenAudioDevice(physical,&spec);if(!next){status="No audio output; waiting for a device";return false;}
  if(!output){output=SDL_CreateAudioStream(&spec,&spec);if(output)SDL_SetAudioStreamGetCallback(output,Mix,nullptr);}
  if(!output){SDL_CloseAudioDevice(next);return false;}
  SDL_UnbindAudioStream(output);if(device)SDL_CloseAudioDevice(device);device=next;
  if(!SDL_BindAudioStream(device,output)){SDL_CloseAudioDevice(device);device=0;status="Audio output unavailable; retrying";return false;}
  SDL_ResumeAudioDevice(device);return true;
}
}

namespace DesktopAudio {
bool Initialize(const std::string &root){if(initialized)return true;audioReady=SDL_InitSubSystem(SDL_INIT_AUDIO);initialized=true;preferenceFile=(std::filesystem::u8path(root)/"desktop-audio.cfg").u8string();std::ifstream file(std::filesystem::u8path(preferenceFile));std::getline(file,preference);if(audioReady)OpenOutput();else status="Audio unavailable; waiting for an output backend";return true;}
void Shutdown(){
  NativeAudioOutput::StopMicCapture();
  CloseOutput();
  {
    std::lock_guard<std::mutex> lk(workerMutex);
    for(int i = 0; i < NativeStreamMixer::kSlotCount; ++i){
      NativeStreamMixer::Global().Slot(i).Deactivate();
      workers[i].reset();
    }
  }
  NativeStreamMixer::Global().ResetAll();
  sfx.store(nullptr, std::memory_order_release);
  sfxUser.store(nullptr, std::memory_order_relaxed);
  if(audioReady)SDL_QuitSubSystem(SDL_INIT_AUDIO);
  initialized=audioReady=false;
  std::fprintf(stderr,"Desktop audio: longest callback %llu us\n",(unsigned long long)maxCallbackUs.load());
}
std::vector<std::string> Devices(){std::vector<std::string> result;if(!audioReady)return result;int count=0;auto ids=SDL_GetAudioPlaybackDevices(&count);for(int i=0;i<count;++i)if(auto name=SDL_GetAudioDeviceName(ids[i]))result.emplace_back(name);SDL_free(ids);return result;}
const std::string &Preference(){return preference;}
void Select(const std::string &name){preference=name;std::ofstream file(std::filesystem::u8path(preferenceFile+".partial"));file<<name<<'\n';file.close();if(file)SDL_RenamePath((preferenceFile+".partial").c_str(),preferenceFile.c_str());if(audioReady)OpenOutput();}
std::string micPreference;
std::vector<std::string> MicDevices(){std::vector<std::string> result;if(!audioReady)return result;int count=0;auto ids=SDL_GetAudioRecordingDevices(&count);for(int i=0;i<count;++i)if(auto name=SDL_GetAudioDeviceName(ids[i]))result.emplace_back(name);SDL_free(ids);return result;}
const std::string &MicPreference(){return micPreference;}
void SelectMic(const std::string &name){micPreference=name;if(NativeAudioOutput::IsMicCaptureActive()){NativeAudioOutput::StopMicCapture();NativeAudioOutput::StartMicCapture();}}
const char *Status(){return status.c_str();}
void Pump(){if(!initialized)return;static auto previous=std::chrono::steady_clock::now();static std::vector<std::string> old;auto now=std::chrono::steady_clock::now();if(now-previous<std::chrono::seconds(1))return;previous=now;if(!audioReady)audioReady=SDL_InitSubSystem(SDL_INIT_AUDIO);auto devices=Devices();if(audioReady && (!device || (!preference.empty() && devices!=old)))OpenOutput();old=std::move(devices);}
}

namespace NativeAudioOutput {
bool Open(Callback callback,void *user){
  sfxUser.store(user, std::memory_order_relaxed);
  sfx.store(callback, std::memory_order_release);
  return initialized;
}
void Close(){
  sfx.store(nullptr, std::memory_order_release);
  sfxUser.store(nullptr, std::memory_order_relaxed);
}
bool StartMicCapture(){
  std::lock_guard<std::mutex> lk(micMutex);
  if(micActive.load(std::memory_order_acquire))
    return true;
  if(!audioReady)
    audioReady = SDL_InitSubSystem(SDL_INIT_AUDIO);
  if(!audioReady)
    return false;
  SDL_AudioSpec micSpec{ SDL_AUDIO_S16, 1, 16000 };
  SDL_AudioDeviceID chosenRec = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
  if(!DesktopAudio::MicPreference().empty()){
    int count = 0;
    if(auto ids = SDL_GetAudioRecordingDevices(&count)){
      for(int i = 0; i < count; ++i){
        if(const char *nm = SDL_GetAudioDeviceName(ids[i]); nm && DesktopAudio::MicPreference() == nm){
          chosenRec = ids[i];
          break;
        }
      }
      SDL_free(ids);
    }
  }
  micStream = SDL_OpenAudioDeviceStream(chosenRec, &micSpec, nullptr, nullptr);
  if(!micStream)
    return false;
  if(!SDL_ResumeAudioStreamDevice(micStream)){
    SDL_DestroyAudioStream(micStream);
    micStream = nullptr;
    return false;
  }
  micActive.store(true, std::memory_order_release);
  return true;
}
void StopMicCapture(){
  std::lock_guard<std::mutex> lk(micMutex);
  micActive.store(false, std::memory_order_release);
  if(micStream){
    SDL_DestroyAudioStream(micStream);
    micStream = nullptr;
  }
}
bool IsMicCaptureActive(){
  return micActive.load(std::memory_order_acquire);
}
bool PopMicFrame16k(int16_t outSamples[320]){
  if(!outSamples || !micActive.load(std::memory_order_acquire))
    return false;
  std::lock_guard<std::mutex> lk(micMutex);
  if(!micStream)
    return false;
  constexpr int kFrameBytes = 320 * int(sizeof(int16_t));
  if(SDL_GetAudioStreamAvailable(micStream) < kFrameBytes)
    return false;
  return SDL_GetAudioStreamData(micStream, outSamples, kFrameBytes) == kFrameBytes;
}
}

namespace platform {
uint32_t audioProbeDuration(const char *path){Decoder d;return d.Open(path)?uint32_t(d.Duration()):0;}
std::string audioProbeTitle(const char *path){Decoder d;if(!d.Open(path))return {};auto entry=av_dict_get(d.format->metadata,"title",nullptr,0);return entry?entry->value:"";}

void audioStopStream(int i){
  if(i < 0 || i >= NativeStreamMixer::kSlotCount) return;
  NativeStreamMixer::Global().Slot(i).Deactivate();
  std::unique_ptr<StreamWorker> old;
  {
    std::lock_guard<std::mutex> lk(workerMutex);
    old = std::move(workers[i]);
  }
  old.reset(); // stops and joins cleanly before slot can be reused
}

bool audioLoadStream(int i,const char *path,int position,bool loop,bool autoStart){
  if(i < 0 || i >= NativeStreamMixer::kSlotCount) return false;
  audioStopStream(i);
  auto w = std::make_unique<StreamWorker>();
  w->slotIndex = i;
  if(!w->decoder.Open(path)) return false;
  w->duration = w->decoder.Duration();
  w->startMs = std::max(0, position);
  if(w->duration) w->startMs = std::min(w->startMs, w->duration);
  NativeStreamMixer::Global().Slot(i).Prepare(w->startMs, w->duration, loop, !autoStart);
  w->worker = std::thread(&StreamWorker::Run, w.get());
  {
    std::lock_guard<std::mutex> lk(workerMutex);
    workers[i] = std::move(w);
  }
  return true;
}

void audioPlayStream(int i){ NativeStreamMixer::Global().SetPaused(i, false); }
void audioPauseStream(int i,bool pause){ NativeStreamMixer::Global().SetPaused(i, pause); }
void audioSetStreamVolume(int i,float l,float r){ NativeStreamMixer::Global().SetVolume(i, std::clamp(l, 0.f, 1.25f), std::clamp(r, 0.f, 1.25f)); }
void audioSetStreamLoop(int i,bool loop){ NativeStreamMixer::Global().SetLoop(i, loop); }
int audioGetStreamPosition(int i){ return NativeStreamMixer::Global().PositionMs(i); }
int audioGetStreamDuration(int i){ return NativeStreamMixer::Global().DurationMs(i); }
bool audioIsStreamPlaying(int i){ return NativeStreamMixer::Global().IsPlaying(i); }
bool audioGetStreamSpectrum(int i,float outBands[16]){ return NativeStreamMixer::Global().GetSpectrum(i, outBands); }
}

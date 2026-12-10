#include "DesktopAudio.h"
#include "NativeAudioOutput.h"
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
constexpr unsigned Rate=48000, Capacity=32768;

// Precomputed 512-sample Hann window (eliminates per-frame std::cos() inside
// spectrum capture).
const std::array<float, 512> &HannWindow512() {
  static const std::array<float, 512> table = []() {
    std::array<float, 512> w{};
    constexpr float kTwoPi = 6.28318530718f;
    for(unsigned k = 0; k < 512; ++k)
      w[k] = 0.5f * (1.0f - std::cos(kTwoPi * float(k) / 511.0f));
    return w;
  }();
  return table;
}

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
struct Media {
  static constexpr unsigned VisSize=512;
  Decoder decoder;std::thread worker;std::atomic<bool> stop{false},paused{false},loop{false},eof{false};
  std::atomic<float> left{1},right{1};std::atomic<uint64_t> read{0},write{0},played{0};
  std::array<float,Capacity*2> samples{};int duration=0,startMs=0;
  std::array<float,VisSize> visSamples{};std::atomic<uint32_t> visWrite{0};
  ~Media(){stop=true;if(worker.joinable())worker.join();}
  void Push(const float *pcm,int frames){for(int i=0;i<frames && !stop;){
    auto w=write.load(std::memory_order_relaxed),r=read.load(std::memory_order_acquire);
    unsigned count=unsigned(std::min<uint64_t>(frames-i,Capacity-(w-r)));
    if(!count){std::this_thread::sleep_for(std::chrono::milliseconds(2));continue;}
    for(unsigned n=0;n<count;++n){samples[((w+n)%Capacity)*2]=pcm[size_t(i+n)*2];samples[((w+n)%Capacity)*2+1]=pcm[size_t(i+n)*2+1];}
    write.store(w+count,std::memory_order_release);i+=int(count);
  }}
  void Run(){std::vector<float> pcm;
    if(startMs>0 && !decoder.Seek(startMs)){eof=true;return;}
    int64_t skipUntil=int64_t(startMs)*Rate/1000;
    do {
      bool produced=false;
      while(!stop && decoder.Next()) {
        auto *f=decoder.frame;int frames=int(av_rescale_rnd(swr_get_delay(decoder.resampler,decoder.codec->sample_rate)+f->nb_samples,Rate,decoder.codec->sample_rate,AV_ROUND_UP));
        pcm.resize(size_t(frames)*2);uint8_t *output=reinterpret_cast<uint8_t*>(pcm.data());
        frames=swr_convert(decoder.resampler,&output,frames,const_cast<const uint8_t**>(f->extended_data),f->nb_samples);if(frames<0){stop=true;break;}
        int skip=0;
        if(skipUntil>0 && f->best_effort_timestamp!=AV_NOPTS_VALUE){auto at=av_rescale_q(f->best_effort_timestamp,decoder.format->streams[decoder.track]->time_base,AVRational{1,int(Rate)});skip=int(std::clamp<int64_t>(skipUntil-at,0,frames));if(skip<frames)skipUntil=0;}
        if(frames>skip){produced=true;Push(pcm.data()+size_t(skip)*2,frames-skip);}
      }
      // Drain the resampler too, so the last fractional-rate samples survive EOF.
      pcm.resize(8192);while(!stop){uint8_t *out=reinterpret_cast<uint8_t*>(pcm.data());int frames=swr_convert(decoder.resampler,&out,4096,nullptr,0);if(frames<=0)break;produced=true;Push(pcm.data(),frames);}
      if(!stop && produced && loop && decoder.Seek(0)){skipUntil=0;continue;}break;
    }while(!stop);
    eof=true;
  }
};
SDL_AudioStream *output=nullptr;SDL_AudioDeviceID device=0;
NativeAudioOutput::Callback sfx=nullptr;void *sfxUser=nullptr;
// media[] is owned by the SDL audio thread (swapped only under SDL_LockAudioStream).
// slotShadow[] mirrors the active shared_ptrs under slotMutex so atomic getters/setters
// and spectrum reads never block the real-time audio callback via SDL_LockAudioStream.
std::array<std::shared_ptr<Media>,4> media;
std::array<std::shared_ptr<Media>,4> slotShadow;
std::mutex slotMutex;
std::mutex retireMutex;
std::vector<std::thread> retiredReapers;
std::string preference,preferenceFile,status="Audio not initialized";
bool initialized=false,audioReady=false;std::atomic<uint64_t> underruns{0},maxCallbackUs{0};
float gDialogueDuckGain = 1.0f;

struct Lock {Lock(){if(output)SDL_LockAudioStream(output);}~Lock(){if(output)SDL_UnlockAudioStream(output);}};

void RetireMediaAsync(std::shared_ptr<Media> old) {
  if(!old) return;
  old->stop.store(true, std::memory_order_release);
  // Join the decoder worker off the VR game thread to avoid station-switch hitches.
  std::thread reaper([m = std::move(old)]() mutable { m.reset(); });
  std::lock_guard<std::mutex> lock(retireMutex);
  // Prune any previously finished reapers before appending.
  if(retiredReapers.size() >= 8) {
    for(auto &t : retiredReapers) if(t.joinable()) t.join();
    retiredReapers.clear();
  }
  retiredReapers.push_back(std::move(reaper));
}

void FlushRetiredMedia() {
  std::vector<std::thread> pending;
  {
    std::lock_guard<std::mutex> lock(retireMutex);
    pending.swap(retiredReapers);
  }
  for(auto &t : pending) if(t.joinable()) t.join();
}

std::shared_ptr<Media> ShadowSlot(int i) {
  if(i < 0 || i >= int(slotShadow.size())) return nullptr;
  std::lock_guard<std::mutex> lock(slotMutex);
  return slotShadow[i];
}

void SDLCALL Mix(void*,SDL_AudioStream *stream,int additional,int) {
  auto begin=std::chrono::steady_clock::now();
  std::array<int16_t,2048> sfxPcm{};
  std::array<float,2048> bus{};
  std::array<int16_t,2048> outPcm{};
  for(int remain=(additional+3)/4;remain>0;){
    int count=std::min(remain,1024);
    std::fill_n(sfxPcm.data(),count*2,int16_t(0));
    if(sfx)sfx(sfxUser,sfxPcm.data(),count);
    for(int k=0;k<count*2;++k)
      bus[k]=float(sfxPcm[k]);

    // Smart dialogue ducking: smoothly attenuate radio (0) & LovePad (3) by ~7 dB
    // while mission dialogue (stream 1) is actively playing.
    const auto *dlg = media[1].get();
    const bool dialogueActive = dlg && !dlg->paused.load(std::memory_order_relaxed) &&
      !(dlg->eof.load(std::memory_order_relaxed) &&
        dlg->read.load(std::memory_order_relaxed) == dlg->write.load(std::memory_order_acquire));
    const float targetDuck = dialogueActive ? 0.45f : 1.0f;
    const float duckAlpha = dialogueActive ? 0.08f : 0.025f;
    gDialogueDuckGain += (targetDuck - gDialogueDuckGain) * duckAlpha;

    for(size_t slotIdx=0;slotIdx<media.size();++slotIdx){
      auto *m=media[slotIdx].get();
      if(!m || m->paused.load(std::memory_order_relaxed))continue;
      auto r=m->read.load(std::memory_order_relaxed),w=m->write.load(std::memory_order_acquire);
      int available=int(std::min<uint64_t>(count,w-r));
      const float duck = (slotIdx == 0 || slotIdx == 3) ? gDialogueDuckGain : 1.0f;
      const float l=m->left.load(std::memory_order_relaxed)*32767.f*duck;
      const float rr=m->right.load(std::memory_order_relaxed)*32767.f*duck;
      uint32_t vw=m->visWrite.load(std::memory_order_relaxed);
      for(int n=0;n<available;++n){
        const float sl=m->samples[((r+n)%Capacity)*2],sr=m->samples[((r+n)%Capacity)*2+1];
        m->visSamples[(vw+uint32_t(n))%Media::VisSize]=0.5f*(sl+sr);
        bus[n*2]   += sl*l;
        bus[n*2+1] += sr*rr;
      }
      if(available>0)m->visWrite.store(vw+uint32_t(available),std::memory_order_release);
      m->read.store(r+available,std::memory_order_release);
      m->played.fetch_add(uint64_t(available),std::memory_order_relaxed);
      if(available<count && !m->eof.load(std::memory_order_relaxed))++underruns;
    }
    // Single soft-knee master limiter across summed SFX + music/dialogue streams.
    for(int k=0;k<count*2;++k)
      outPcm[k]=QuestAudioDsp::SoftClipSample(int32_t(std::lrint(bus[k])));
    SDL_PutAudioStreamData(stream,outPcm.data(),count*4);
    remain-=count;
  }
  auto us=uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-begin).count());auto old=maxCallbackUs.load();while(us>old && !maxCallbackUs.compare_exchange_weak(old,us)){}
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
void Shutdown(){CloseOutput();{std::lock_guard<std::mutex> lk(slotMutex);for(auto &m:slotShadow)m.reset();}for(auto &m:media)m.reset();FlushRetiredMedia();sfx=nullptr;sfxUser=nullptr;gDialogueDuckGain=1.0f;if(audioReady)SDL_QuitSubSystem(SDL_INIT_AUDIO);initialized=audioReady=false;std::fprintf(stderr,"Desktop audio: %llu underruns, longest callback %llu us\n",(unsigned long long)underruns.load(),(unsigned long long)maxCallbackUs.load());}
std::vector<std::string> Devices(){std::vector<std::string> result;if(!audioReady)return result;int count=0;auto ids=SDL_GetAudioPlaybackDevices(&count);for(int i=0;i<count;++i)if(auto name=SDL_GetAudioDeviceName(ids[i]))result.emplace_back(name);SDL_free(ids);return result;}
const std::string &Preference(){return preference;}
void Select(const std::string &name){preference=name;std::ofstream file(std::filesystem::u8path(preferenceFile+".partial"));file<<name<<'\n';file.close();if(file)SDL_RenamePath((preferenceFile+".partial").c_str(),preferenceFile.c_str());if(audioReady)OpenOutput();}
const char *Status(){return status.c_str();}
void Pump(){if(!initialized)return;static auto previous=std::chrono::steady_clock::now();static std::vector<std::string> old;auto now=std::chrono::steady_clock::now();if(now-previous<std::chrono::seconds(1))return;previous=now;if(!audioReady)audioReady=SDL_InitSubSystem(SDL_INIT_AUDIO);auto devices=Devices();if(audioReady && (!device || (!preference.empty() && devices!=old)))OpenOutput();old=std::move(devices);}
}
namespace NativeAudioOutput {
bool Open(Callback callback,void *user){Lock lock;sfx=callback;sfxUser=user;return initialized;}
void Close(){Lock lock;sfx=nullptr;sfxUser=nullptr;}
}
namespace platform {
uint32_t audioProbeDuration(const char *path){Decoder d;return d.Open(path)?uint32_t(d.Duration()):0;}
std::string audioProbeTitle(const char *path){Decoder d;if(!d.Open(path))return {};auto entry=av_dict_get(d.format->metadata,"title",nullptr,0);return entry?entry->value:"";}
void audioStopStream(int i){
  if(i<0 || i>=int(media.size()))return;
  std::shared_ptr<Media> old;
  {Lock lock;old=std::move(media[i]);}
  {std::lock_guard<std::mutex> lk(slotMutex);slotShadow[i].reset();}
  RetireMediaAsync(std::move(old));
}
bool audioLoadStream(int i,const char *path,int position,bool loop,bool autoStart){
  if(i<0 || i>=int(media.size()))return false;
  audioStopStream(i);
  auto m=std::make_shared<Media>();
  if(!m->decoder.Open(path))return false;
  m->duration=m->decoder.Duration();
  m->startMs=std::max(0,position);
  if(m->duration)m->startMs=std::min(m->startMs,m->duration);
  m->loop.store(loop,std::memory_order_relaxed);
  m->paused.store(!autoStart,std::memory_order_relaxed);
  m->worker=std::thread(&Media::Run,m.get());
  {std::lock_guard<std::mutex> lk(slotMutex);slotShadow[i]=m;}
  {Lock lock;media[i]=std::move(m);}
  return true;
}
void audioPlayStream(int i){if(auto m=ShadowSlot(i))m->paused.store(false,std::memory_order_relaxed);}
void audioPauseStream(int i,bool pause){if(auto m=ShadowSlot(i))m->paused.store(pause,std::memory_order_relaxed);}
void audioSetStreamVolume(int i,float l,float r){if(auto m=ShadowSlot(i)){m->left.store(std::clamp(l,0.f,1.f),std::memory_order_relaxed);m->right.store(std::clamp(r,0.f,1.f),std::memory_order_relaxed);}}
void audioSetStreamLoop(int i,bool loop){if(auto m=ShadowSlot(i))m->loop.store(loop,std::memory_order_relaxed);}
int audioGetStreamPosition(int i){auto m=ShadowSlot(i);if(!m)return 0;uint64_t ms=uint64_t(m->startMs)+m->played.load(std::memory_order_relaxed)*1000/Rate;return m->loop.load(std::memory_order_relaxed) && m->duration?int(ms%m->duration):int(std::min<uint64_t>(INT32_MAX,ms));}
int audioGetStreamDuration(int i){auto m=ShadowSlot(i);return m?m->duration:0;}
bool audioIsStreamPlaying(int i){auto m=ShadowSlot(i);return m && !m->paused.load(std::memory_order_relaxed) && !(m->eof.load(std::memory_order_relaxed) && m->read.load(std::memory_order_relaxed)==m->write.load(std::memory_order_acquire));}
bool audioGetStreamSpectrum(int i,float outBands[16]){
  if(!outBands)return false;
  std::fill_n(outBands,16,0.f);
  auto m=ShadowSlot(i);
  if(!m || m->paused.load(std::memory_order_relaxed) || (m->eof.load(std::memory_order_relaxed) && m->read.load(std::memory_order_relaxed)==m->write.load(std::memory_order_acquire)))
    return false;
  std::array<float,Media::VisSize> win{};
  const auto &hann=HannWindow512();
  const uint32_t end=m->visWrite.load(std::memory_order_acquire);
  const uint32_t start=end-Media::VisSize;
  for(unsigned k=0;k<Media::VisSize;++k)
    win[k]=m->visSamples[(start+k)%Media::VisSize]*hann[k];
  constexpr float kTwoPi=6.28318530718f;
  for(int b=0;b<16;++b){
    const float freq=65.f*std::pow(11000.f/65.f,float(b)/15.f);
    const float omega=kTwoPi*freq/float(Rate);
    const float coeff=2.f*std::cos(omega);
    float s0=0.f,s1=0.f,s2=0.f;
    for(unsigned k=0;k<Media::VisSize;++k){
      s0=win[k]+coeff*s1-s2;
      s2=s1;
      s1=s0;
    }
    const float power=std::max(0.f,s1*s1+s2*s2-coeff*s1*s2);
    const float mag=std::sqrt(power)*(2.f/float(Media::VisSize));
    outBands[b]=std::clamp(std::log1pf(mag*20.f)/2.2f,0.f,1.f);
  }
  return true;
}
}

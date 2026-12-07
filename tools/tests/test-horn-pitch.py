"""Exercise the assembled production horn path with synthetic PC/Xbox banks."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

source = Path(sys.argv[1]) / 'src/audio/AudioLogic.cpp'
text = source.read_text()
function = re.search(r'bool8\s+cAudioManager::ProcessVehicleHorn\(.*?\n}', text, re.S)[0]
rows = re.findall(r'\{SFX_\w+, SFX_BANK_\w+, (SFX_CAR_HORN_\w+), (\d+),', text)
assert rows, 'Missing production vehicle settings'
names = list(dict.fromkeys(name for name, _ in rows))
fixture = r'''
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#define AUDIO_ANDROID
#define TRUE true
#define FALSE false
#define SQR(x) ((x)*(x))
#define SET_EMITTING_VOLUME(x)
#define SET_LOOP_OFFSETS(x)
#define SET_SOUND_REFLECTION(x)
using uint32=uint32_t; using uint64=uint64_t; using bool8=bool;
template<class T> T Min(T a,T b){return std::min(a,b);}
enum { SFX_BANK_0, MI_MRWHOOP=999, STATUS_PLAYER=1,
       VEHICLE_HORN_MAX_DIST=40, VEHICLE_HORN_VOLUME=80 };
struct Vehicle {
 bool m_bSirenOrAlarm=false; int m_nCarHornTimer=1,m_nCarHornPattern=0;
 int GetModelIndex(){return 0;} int GetStatus(){return STATUS_PLAYER;}
};
struct cVehicleParams {
 float m_fDistance=1; bool m_bDistanceCalculated=true;
 Vehicle *m_pVehicle; int m_nIndex=0;
};
bool HornPattern[8][44]={};
struct {
 uint32 rate=11025;
 uint32 GetSampleBaseFrequency(uint32){return rate;}
} SampleManager;
struct cAudioManager {
 struct {
  int m_nEntityIndex=0,m_nVolume=0,m_nCounter=0,m_nSampleIndex=0,m_nBankIndex=0,m_nPriority=0;
  uint32 m_nFrequency=0,m_nLoopCount=0;
  bool m_bIs2D=false,m_bStatic=false,m_bReverb=false;
  float m_fDistance=1,m_fSpeedMultiplier=0,m_MaxDistance=0;
  int m_nFramesToPlay=0;
 } m_sQueueSample;
 int m_FrameCounter=0, queued=0;
 bool UsesSirenSwitching(int){return false;}
 void CalculateDistance(bool&,float&){}
 int ComputeVolume(int v,int,float){return v;}
 void AddSampleToRequestedQueue(){++queued;}
 bool8 ProcessVehicleHorn(cVehicleParams&);
};
'''
fixture += 'enum {' + ','.join(names) + '};\n'
fixture += 'struct {int m_nHornSample; uint32 m_nHornFrequency;} aVehicleSettings[] = {\n'
fixture += ',\n'.join('{' + name + ',' + rate + '}' for name, rate in rows) + '};\n'
checks = r'''
int main(){
 Vehicle car; cVehicleParams params; params.m_pVehicle=&car;
 cAudioManager audio; int count=0;
 for(uint32 rate : {11025u,32000u}) {
  SampleManager.rate=rate;
  for(unsigned i=0;i<sizeof(aVehicleSettings)/sizeof(aVehicleSettings[0]);++i){
   params.m_nIndex=i;
   auto setting=aVehicleSettings[i]; int queued=audio.queued;
   assert(audio.ProcessVehicleHorn(params)); assert(audio.queued==queued+1);
   uint32 expected=setting.m_nHornFrequency;
   if(setting.m_nHornSample==SFX_CAR_HORN_PORSCHE)
    expected=uint64(expected)*rate/11025;
   assert(audio.m_sQueueSample.m_nFrequency==expected);
   // Preserve per-car tuning, including lower/higher Porsche variants.
   if(setting.m_nHornSample==SFX_CAR_HORN_PORSCHE)
    assert(std::abs(double(expected)/rate-double(setting.m_nHornFrequency)/11025)<1.0/rate);
   ++count;
  }
 }
 car.m_nCarHornTimer=0; int queued=audio.queued;
 assert(audio.ProcessVehicleHorn(params)); assert(audio.queued==queued);
 printf("Horn pitch: %d production vehicle/bank combinations passed.\n",count);
}
'''
with tempfile.TemporaryDirectory(prefix='lcvr-horn-pitch-') as temp:
    temp = Path(temp)
    cpp = temp / 'test.cpp'
    cpp.write_text('#include <cmath>\n' + fixture + function + checks)
    env = os.environ.copy()
    if os.name == 'nt':
        compiler = os.environ.get('CXX')
        if not compiler:
            root = os.environ.get('LLVM_MINGW_ROOT')
            if root:
                candidate = Path(root) / 'bin' / 'x86_64-w64-mingw32-clang++.exe'
                if candidate.is_file(): compiler = str(candidate)
        if not compiler:
            compiler = shutil.which('x86_64-w64-mingw32-clang++') or shutil.which('clang++') or shutil.which('g++')
        if not compiler:
            for base in (Path('C:/LCVRBuild/.tools'), Path(__file__).resolve().parents[3] / 'LCVRBuild/.tools'):
                if base.is_dir():
                    matches = sorted(base.glob('llvm-mingw-*/bin/x86_64-w64-mingw32-clang++.exe'), reverse=True)
                    if matches: compiler = str(matches[0]); break
        if not compiler:
            raise RuntimeError('Portable llvm-mingw x64 compiler not found; set LLVM_MINGW_ROOT or CXX.')
        exe = temp / 'test.exe'
        command = [compiler, '-std=c++17', '-static-libgcc', '-static-libstdc++', str(cpp), '-o', str(exe)]
    else:
        exe = temp / 'test'
        command = [os.environ.get('CXX', 'c++'), '-std=c++17', str(cpp), '-o', str(exe)]
    subprocess.run(command, cwd=temp, env=env, check=True)
    subprocess.run([str(exe)], check=True)

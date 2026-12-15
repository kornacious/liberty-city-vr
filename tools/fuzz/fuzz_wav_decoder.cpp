#include <cstddef>
#include <cstdint>
#include <vector>

#include "NativeStreamMixer.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if(!data || size == 0)
		return 0;

	NativeStreamMixer::WavDecoder wav;
	if(wav.OpenMemory(data, size)){
		std::vector<float> chunk;
		wav.SeekMs(wav.DurationMs() / 2);
		for(int i = 0; i < 4; ++i){
			if(!wav.ReadNextChunk(chunk, 512))
				break;
		}
	}

	// Also synthesize a RIFF/WAVE prefix with mutated body to exercise deeper fmt/data/IMA branches.
	if(size >= 16){
		std::vector<uint8_t> prefixed;
		prefixed.reserve(size + 12);
		const char hdr[12] = { 'R','I','F','F', 0,0,0,0, 'W','A','V','E' };
		prefixed.insert(prefixed.end(), hdr, hdr + 12);
		prefixed.insert(prefixed.end(), data, data + size);
		NativeStreamMixer::WavDecoder wav2;
		if(wav2.OpenMemory(prefixed.data(), prefixed.size())){
			std::vector<float> chunk;
			wav2.ReadNextChunk(chunk, 256);
		}
	}
	return 0;
}

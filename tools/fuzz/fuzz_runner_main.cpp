#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <random>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

// Standalone deterministic corpus + mutation runner used when compiling without
// -fsanitize=fuzzer (e.g., Windows llvm-mingw, MSVC, and CI smoke CTests).
int main(int argc, char **argv)
{
	// 1. If explicit corpus files are passed on the CLI, execute each one.
	for(int i = 1; i < argc; ++i){
		std::ifstream in(argv[i], std::ios::binary | std::ios::ate);
		if(!in) continue;
		const std::streamoff sz = in.tellg();
		in.seekg(0, std::ios::beg);
		std::vector<uint8_t> buf(sz > 0 ? static_cast<size_t>(sz) : 0u);
		if(!buf.empty())
			in.read(reinterpret_cast<char *>(buf.data()), sz);
		LLVMFuzzerTestOneInput(buf.data(), buf.size());
	}

	// 2. Deterministic edge-case sizes and PRNG-mutated inputs.
	LLVMFuzzerTestOneInput(nullptr, 0);
	static const uint8_t kEmpty[1] = { 0 };
	LLVMFuzzerTestOneInput(kEmpty, 0);
	LLVMFuzzerTestOneInput(kEmpty, 1);

	std::mt19937_64 rng(0x4C43565246555A5AuLL);
	std::vector<uint8_t> buf;
	for(int iter = 0; iter < 512; ++iter){
		const size_t len = (iter < 64) ? static_cast<size_t>(iter) : static_cast<size_t>(rng() % 4096);
		buf.resize(len);
		for(size_t j = 0; j < len; ++j)
			buf[j] = static_cast<uint8_t>(rng() & 0xFFu);
		LLVMFuzzerTestOneInput(buf.data(), buf.size());
	}
	std::printf("Fuzz smoke runner completed 515 deterministic inputs.\n");
	return 0;
}

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "VrLuaVm.h"
#include "VrModLoader.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
	if(!data || size == 0)
		return 0;
	const size_t capped = size > 4096 ? 4096 : size;
	const std::string text(reinterpret_cast<const char *>(data), capped);

	// 1. Fuzz mod.json manifest parser.
	VrModLoader::ModPackage pkg;
	VrModLoader::ParseModManifest(text, "fuzz-mod", pkg);

	// 2. Fuzz .fxt text table parser.
	std::map<std::string, std::vector<uint16_t>> fxt;
	VrModLoader::ParseFxtText(text, fxt);

	// 3. Fuzz sandboxed Lua lexer, parser, and AST evaluator with strict step budget.
	VrLuaVm::Vm vm;
	vm.SetInstructionBudget(2000);
	vm.Exec(text);
	return 0;
}

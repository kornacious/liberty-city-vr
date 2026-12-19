#pragma once
#ifndef LIBERTYVR_NET_SCRIPT_HASH_H
#define LIBERTYVR_NET_SCRIPT_HASH_H

#include "monocypher.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace lcvr::net {

// Computes a deterministic, order-independent 32-bit BLAKE2b script manifest hash over
// loaded CLEO/Lua scripts. Returns 0 when no scripts are loaded, and is guaranteed
// non-zero when at least one script is present so SessionManifest::allowedScriptManifestHash
// cleanly distinguishes vanilla lobbies (0) from authorized modded lobbies (non-zero).
inline uint32_t ComputeScriptManifestHash(std::vector<std::pair<std::string, std::string>> scripts)
{
	if(scripts.empty())
		return 0u;

	for(auto &kv : scripts){
		for(char &c : kv.first)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	}
	std::sort(scripts.begin(), scripts.end(),
		[](const auto &a, const auto &b) {
			if(a.first != b.first) return a.first < b.first;
			return a.second < b.second;
		});

	crypto_blake2b_ctx ctx;
	crypto_blake2b_init(&ctx, 32);
	static const uint8_t kDomain[] = { 'L','C','V','R','S','C','R','1' };
	crypto_blake2b_update(&ctx, kDomain, sizeof(kDomain));
	const uint8_t sep = 0u;
	for(const auto &kv : scripts){
		crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(kv.first.data()), kv.first.size());
		crypto_blake2b_update(&ctx, &sep, 1);
		crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t *>(kv.second.data()), kv.second.size());
		crypto_blake2b_update(&ctx, &sep, 1);
	}
	uint8_t digest[32]{};
	crypto_blake2b_final(&ctx, digest);

	const uint32_t h = static_cast<uint32_t>(digest[0]) |
	                   (static_cast<uint32_t>(digest[1]) << 8u) |
	                   (static_cast<uint32_t>(digest[2]) << 16u) |
	                   (static_cast<uint32_t>(digest[3]) << 24u);
	return h == 0u ? 1u : h;
}

} // namespace lcvr::net

#endif // LIBERTYVR_NET_SCRIPT_HASH_H

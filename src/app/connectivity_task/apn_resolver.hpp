#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fortico {
namespace app {
namespace apn_resolver {

struct OperatorApnProfile {
	const char* plmn;
	const char* operatorName;
	const char* primaryApn;
	const char* fallbackApn;
};

constexpr OperatorApnProfile kKnownOperators[] = {
	{"646-01", "Airtel Madagascar", "internet.mg.airtel.com", "internet"},
	{"646-02", "Orange Madagascar", "orangenet", "internet"},
	{"646-04", "Yas/Telma Madagascar", "internet", nullptr},
	{"646-05", "Blueline Madagascar", "blueline", "internet"},
};

inline bool isDigitChar(char ch)
{
	return ch >= '0' && ch <= '9';
}

/// Extracts MCC-MNC (e.g. "646-04") from a SIM7600 "+CPSI: ..." response.
/// Expects format "+CPSI: <System Mode>,<Operation Mode>,<MCC>-<MNC>,...".
inline bool parsePlmnFromCpsi(const char* cpsiResponse,
							  char* outPlmn,
							  std::size_t outSize)
{
	if (cpsiResponse == nullptr || outPlmn == nullptr || outSize < 8U) {
		return false;
	}
	outPlmn[0] = '\0';

	const char* cpsi = std::strstr(cpsiResponse, "+CPSI:");
	if (cpsi == nullptr || std::strstr(cpsi, "NO SERVICE") != nullptr) {
		return false;
	}

	const char* cursor = cpsi;
	for (uint8_t commaCount = 0U; commaCount < 2U; ++commaCount) {
		cursor = std::strchr(cursor, ',');
		if (cursor == nullptr) {
			return false;
		}
		++cursor;
	}
	while (*cursor == ' ') {
		++cursor;
	}

	// Expect 3-digit MCC, '-', 2- or 3-digit MNC.
	if (!isDigitChar(cursor[0]) || !isDigitChar(cursor[1]) ||
		!isDigitChar(cursor[2]) || cursor[3] != '-') {
		return false;
	}
	std::size_t mncLen = 0U;
	while (isDigitChar(cursor[4U + mncLen]) && mncLen < 3U) {
		++mncLen;
	}
	if (mncLen < 2U || isDigitChar(cursor[4U + mncLen])) {
		return false;
	}

	const std::size_t totalLen = 4U + mncLen;
	if (totalLen >= outSize) {
		return false;
	}
	std::memcpy(outPlmn, cursor, totalLen);
	outPlmn[totalLen] = '\0';
	if (std::strcmp(outPlmn, "000-00") == 0 ||
		std::strcmp(outPlmn, "000-000") == 0) {
		outPlmn[0] = '\0';
		return false;
	}
	return true;
}

/// Extracts MCC-MNC (e.g. "646-01") from the first 5 digits of an IMSI
/// returned by AT+CIMI (14 to 15 consecutive digits).
inline bool parsePlmnFromImsi(const char* cimiResponse,
							  char* outPlmn,
							  std::size_t outSize)
{
	if (cimiResponse == nullptr || outPlmn == nullptr || outSize < 7U) {
		return false;
	}
	outPlmn[0] = '\0';

	const char* p = cimiResponse;
	while (*p != '\0') {
		if (!isDigitChar(*p)) {
			++p;
			continue;
		}
		std::size_t runLen = 0U;
		while (isDigitChar(p[runLen])) {
			++runLen;
		}
		if (runLen >= 14U && runLen <= 16U) {
			outPlmn[0] = p[0];
			outPlmn[1] = p[1];
			outPlmn[2] = p[2];
			outPlmn[3] = '-';
			outPlmn[4] = p[3];
			outPlmn[5] = p[4];
			outPlmn[6] = '\0';
			if (std::strcmp(outPlmn, "000-00") == 0) {
				outPlmn[0] = '\0';
				return false;
			}
			return true;
		}
		p += runLen;
	}
	return false;
}

inline OperatorApnProfile resolveOperatorProfile(const char* plmn,
												 const char* defaultApn)
{
	if (plmn != nullptr && plmn[0] != '\0') {
		for (const auto& entry : kKnownOperators) {
			if (std::strcmp(plmn, entry.plmn) == 0) {
				return entry;
			}
		}
	}
	return OperatorApnProfile{
		(plmn != nullptr && plmn[0] != '\0') ? plmn : "unknown",
		"Generique",
		defaultApn,
		nullptr};
}

/// Selects primary APN or fallback APN (when distinct and available) based on
/// the attempt index so SIM profiles requiring the generic "internet" APN
/// still succeed automatically.
inline const char* selectApn(const OperatorApnProfile& profile,
							 uint8_t attemptIndex)
{
	if (profile.fallbackApn != nullptr && profile.fallbackApn[0] != '\0' &&
		(attemptIndex % 2U) == 1U) {
		return profile.fallbackApn;
	}
	return profile.primaryApn;
}

}  // namespace apn_resolver
}  // namespace app
}  // namespace fortico

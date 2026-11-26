#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace fortico {
namespace app {
namespace radio_fallback {

enum class RadioMode : uint8_t {
	Auto = 2U,
	Wcdma3G = 14U
};

inline const char* radioModeLabel(RadioMode mode)
{
	switch (mode) {
	case RadioMode::Wcdma3G:
		return "3G_WCDMA";
	case RadioMode::Auto:
	default:
		return "AUTO";
	}
}

/// Parses RSRP (in 0.1 dBm, e.g. -1129 for -112.9 dBm) from a SIM7600
/// "+CPSI: LTE,Online,..." response. Returns false if not LTE or malformed.
inline bool parseLteRsrpTenthsDbm(const char* cpsiResponse,
									int32_t& outRsrpTenthsDbm)
{
	if (cpsiResponse == nullptr) {
		return false;
	}
	const char* cpsi = std::strstr(cpsiResponse, "+CPSI:");
	if (cpsi == nullptr || std::strstr(cpsi, "LTE") == nullptr) {
		return false;
	}

	// +CPSI: LTE,Online,646-04,0xA80B,107012907,227,EUTRAN-BAND1,124,3,3,-99,-1129,-854,15
	// RSRP is field index 11 (after 11 commas).
	const char* cursor = cpsi;
	for (uint8_t commaCount = 0U; commaCount < 11U; ++commaCount) {
		cursor = std::strchr(cursor, ',');
		if (cursor == nullptr) {
			return false;
		}
		++cursor;
	}

	while (*cursor == ' ') {
		++cursor;
	}

	bool negative = false;
	if (*cursor == '-') {
		negative = true;
		++cursor;
	} else if (*cursor == '+') {
		++cursor;
	}

	if (*cursor < '0' || *cursor > '9') {
		return false;
	}

	int32_t value = 0;
	while (*cursor >= '0' && *cursor <= '9') {
		value = value * 10 + static_cast<int32_t>(*cursor - '0');
		++cursor;
	}

	outRsrpTenthsDbm = negative ? -value : value;
	return true;
}

inline bool isWeakLteSignal(const char* cpsiResponse,
							int32_t thresholdTenthsDbm = -1000)
{
	int32_t rsrpTenthsDbm = 0;
	return parseLteRsrpTenthsDbm(cpsiResponse, rsrpTenthsDbm) &&
		rsrpTenthsDbm <= thresholdTenthsDbm;
}

struct RadioFallbackState {
	static constexpr uint8_t WeakSignalFailureThreshold = 2U;
	static constexpr uint8_t DefaultFailureThreshold = 3U;
	static constexpr int32_t WeakLteRsrpThresholdTenthsDbm = -1000;

	RadioMode currentMode = RadioMode::Auto;
	uint8_t consecutiveFailures = 0U;

	void recordSuccess()
	{
		consecutiveFailures = 0U;
	}

	bool recordFailure(bool weakLte, RadioMode& nextMode)
	{
		if (consecutiveFailures < 255U) {
			++consecutiveFailures;
		}
		const uint8_t threshold = weakLte ? WeakSignalFailureThreshold
										  : DefaultFailureThreshold;
		if (consecutiveFailures < threshold) {
			nextMode = currentMode;
			return false;
		}

		consecutiveFailures = 0U;
		switch (currentMode) {
		case RadioMode::Auto:
			currentMode = RadioMode::Wcdma3G;
			break;
		case RadioMode::Wcdma3G:
		default:
			currentMode = RadioMode::Auto;
			break;
		}
		nextMode = currentMode;
		return true;
	}
};

}  // namespace radio_fallback
}  // namespace app
}  // namespace fortico

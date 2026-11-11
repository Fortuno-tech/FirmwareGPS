#include <unity.h>

#include "drivers/sim7600/sim7600_idle_callback.h"

using namespace fortico;

namespace {

struct CallbackStats {
	uint32_t calls;
	uint32_t nowMs;
	uint32_t lastCallMs;
	uint32_t maximumGapMs;
};

void recordCallback(void* context)
{
	CallbackStats* stats = static_cast<CallbackStats*>(context);
	if (stats->calls != 0U) {
		const uint32_t gap = stats->nowMs - stats->lastCallMs;
		if (gap > stats->maximumGapMs) stats->maximumGapMs = gap;
	}
	++stats->calls;
	stats->lastCallMs = stats->nowMs;
}

class SilentModem {
public:
	explicit SilentModem(CallbackStats& stats) : _stats(stats), _keepAlive(), _nowMs(0U)
	{
		_keepAlive.set(&recordCallback, &_stats);
	}

	bool waitForResponse(uint32_t timeoutMs)
	{
		const uint32_t startedAtMs = _nowMs;
		uint32_t lastCallbackMs = startedAtMs;
		while (_nowMs - startedAtMs < timeoutMs) {
			++_nowMs;
			_stats.nowMs = _nowMs;
			_keepAlive.serviceIfDue(_nowMs, lastCallbackMs);
		}
		return false;
	}

	uint32_t elapsedMs() const { return _nowMs; }

private:
	CallbackStats& _stats;
	drivers::Sim7600IdleCallback _keepAlive;
	uint32_t _nowMs;
};

void test_silent_modem_wait_feeds_callback_during_20_seconds()
{
	CallbackStats stats{};
	SilentModem modem(stats);

	TEST_ASSERT_FALSE(modem.waitForResponse(20000U));
	TEST_ASSERT_EQUAL_UINT32(20000U, modem.elapsedMs());
	TEST_ASSERT_EQUAL_UINT32(
		20000U / hardware::SIM7600_IDLE_CALLBACK_INTERVAL_MS, stats.calls);
	TEST_ASSERT_EQUAL_UINT32(
		hardware::SIM7600_IDLE_CALLBACK_INTERVAL_MS, stats.maximumGapMs);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main()
{
	UNITY_BEGIN();
	RUN_TEST(test_silent_modem_wait_feeds_callback_during_20_seconds);
	return UNITY_END();
}

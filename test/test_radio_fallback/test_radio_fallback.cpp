// test/test_radio_fallback/test_radio_fallback.cpp
// Tests unitaires natifs (Unity / PlatformIO native) pour radio_fallback_policy.hpp
// Couverture : parseLteRsrpTenthsDbm, isWeakLteSignal, RadioFallbackState.

#include <unity.h>

#include "app/connectivity_task/radio_fallback_policy.hpp"

using fortico::app::radio_fallback::RadioFallbackState;
using fortico::app::radio_fallback::RadioMode;
using fortico::app::radio_fallback::isWeakLteSignal;
using fortico::app::radio_fallback::parseLteRsrpTenthsDbm;
using fortico::app::radio_fallback::radioModeLabel;

// ---------------------------------------------------------------------------
// parseLteRsrpTenthsDbm — parsing correct
// ---------------------------------------------------------------------------

static void testParseLteRsrpTenthsDbm_valid_negative()
{
	// Réponse réelle observée en terrain Yas Madagascar (LTE BAND1)
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012907,227,EUTRAN-BAND1,124,3,3,-87,-1101,-807,15\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_TRUE(parseLteRsrpTenthsDbm(cpsi, rsrp));
	TEST_ASSERT_EQUAL_INT32(-1101, rsrp);
}

static void testParseLteRsrpTenthsDbm_weak_signal()
{
	// RSRP = -112.9 dBm → -1129 (en dessous du seuil de -108 dBm)
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,-1129,-844,15\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_TRUE(parseLteRsrpTenthsDbm(cpsi, rsrp));
	TEST_ASSERT_EQUAL_INT32(-1129, rsrp);
}

static void testParseLteRsrpTenthsDbm_good_signal()
{
	// RSRP = -85.0 dBm → -850 (signal correct, au-dessus du seuil)
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-68,-850,-750,15\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_TRUE(parseLteRsrpTenthsDbm(cpsi, rsrp));
	TEST_ASSERT_EQUAL_INT32(-850, rsrp);
}

static void testParseLteRsrpTenthsDbm_response_with_prefix_whitespace()
{
	// Avec le préfixe AT+CPSI? renvoyé par le modem
	const char* cpsi =
		"AT+CPSI?\r\n"
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,-1116,-844,15\r\n"
		"\r\n"
		"OK\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_TRUE(parseLteRsrpTenthsDbm(cpsi, rsrp));
	TEST_ASSERT_EQUAL_INT32(-1116, rsrp);
}

// ---------------------------------------------------------------------------
// parseLteRsrpTenthsDbm — cas d'échec attendus
// ---------------------------------------------------------------------------

static void testParseLteRsrpTenthsDbm_notLte_wcdma()
{
	// Modem en 3G WCDMA : ne doit pas parser (pas LTE)
	const char* cpsi =
		"+CPSI: WCDMA,Online,646-04,0xA80B,2,91,WCDMA,10750,484,-84,-12\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm(cpsi, rsrp));
}

static void testParseLteRsrpTenthsDbm_notLte_gsm()
{
	// Modem en 2G GSM
	const char* cpsi =
		"+CPSI: GSM,Online,646-04,0xA80B,2,91,GSM,0,0,0\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm(cpsi, rsrp));
}

static void testParseLteRsrpTenthsDbm_nullptr()
{
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm(nullptr, rsrp));
}

static void testParseLteRsrpTenthsDbm_empty_string()
{
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm("", rsrp));
}

static void testParseLteRsrpTenthsDbm_malformed_too_few_fields()
{
	// Seulement 5 champs, RSRP inaccessible
	const char* cpsi = "+CPSI: LTE,Online,646-04,0xA80B,107012877\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm(cpsi, rsrp));
}

static void testParseLteRsrpTenthsDbm_malformed_non_numeric_rsrp()
{
	// Champ RSRP = "N/A"
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,N/A,-844,15\r\n";
	int32_t rsrp = 0;
	TEST_ASSERT_FALSE(parseLteRsrpTenthsDbm(cpsi, rsrp));
}

// ---------------------------------------------------------------------------
// isWeakLteSignal
// ---------------------------------------------------------------------------

static void testIsWeakLteSignal_belowThreshold()
{
	// RSRP = -104.5 dBm → -1045 <= -1000 → signal faible (cas réel Yas Band 1)
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012907,227,EUTRAN-BAND1,124,3,3,-95,-1045,-772,19\r\n";
	TEST_ASSERT_TRUE(isWeakLteSignal(cpsi));
}

static void testIsWeakLteSignal_atThreshold()
{
	// RSRP = -100.0 dBm → -1000 == seuil → considéré faible (<=)
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,-1000,-844,15\r\n";
	TEST_ASSERT_TRUE(isWeakLteSignal(cpsi));
}

static void testIsWeakLteSignal_aboveThreshold()
{
	// RSRP = -99.9 dBm → -999 > -1000 → signal acceptable
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-68,-999,-750,15\r\n";
	TEST_ASSERT_FALSE(isWeakLteSignal(cpsi));
}

static void testIsWeakLteSignal_goodSignal()
{
	// RSRP = -85.0 dBm → largement suffisant
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-68,-850,-750,15\r\n";
	TEST_ASSERT_FALSE(isWeakLteSignal(cpsi));
}

static void testIsWeakLteSignal_notLte_alwaysFalse()
{
	// En WCDMA : isWeakLteSignal doit retourner false (pas de LTE à évaluer)
	const char* cpsi =
		"+CPSI: WCDMA,Online,646-04,0xA80B,2,91,WCDMA,10750,484,-84,-12\r\n";
	TEST_ASSERT_FALSE(isWeakLteSignal(cpsi));
}

static void testIsWeakLteSignal_customThreshold()
{
	// RSRP = -101.0 dBm → -1010 < seuil custom de -900 → faible
	const char* cpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,-1010,-844,15\r\n";
	TEST_ASSERT_TRUE(isWeakLteSignal(cpsi, -900));
	// Mais > seuil de -1050 → pas faible pour ce seuil
	TEST_ASSERT_FALSE(isWeakLteSignal(cpsi, -1050));
}

// ---------------------------------------------------------------------------
// RadioFallbackState — séquence de dégradation
// ---------------------------------------------------------------------------

static void testRadioFallbackState_initialState()
{
	RadioFallbackState state;
	TEST_ASSERT_EQUAL_UINT8(0U, state.consecutiveFailures);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto),
						  static_cast<int>(state.currentMode));
}

static void testRadioFallbackSequence_weakLte_triggersAt2Failures()
{
	RadioFallbackState state;
	RadioMode next = RadioMode::Auto;
	const char* weakCpsi =
		"+CPSI: LTE,Online,646-04,0xA80B,107012877,227,EUTRAN-BAND3,1597,5,5,-92,-1129,-844,15\r\n";
	const bool weak = isWeakLteSignal(weakCpsi);

	// 1er échec avec signal faible → pas encore de basculement
	bool switched = state.recordFailure(weak, next);
	TEST_ASSERT_FALSE(switched);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto), static_cast<int>(next));

	// 2e échec → seuil WeakSignalFailureThreshold (2) atteint → bascule en 3G
	switched = state.recordFailure(weak, next);
	TEST_ASSERT_TRUE(switched);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Wcdma3G), static_cast<int>(next));
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Wcdma3G),
						  static_cast<int>(state.currentMode));
	TEST_ASSERT_EQUAL_UINT8(0U, state.consecutiveFailures);
}

static void testRadioFallbackSequence_3G_to_Auto()
{
	RadioFallbackState state;
	RadioMode next = RadioMode::Auto;

	// Passer directement en mode 3G
	state.currentMode = RadioMode::Wcdma3G;

	// 3 échecs sans LTE faible → seuil DefaultFailureThreshold (3) → retour en Auto (pas de 2G)
	for (uint8_t i = 0U; i < 2U; ++i) {
		bool switched = state.recordFailure(false, next);
		TEST_ASSERT_FALSE(switched);
	}
	bool switched = state.recordFailure(false, next);
	TEST_ASSERT_TRUE(switched);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto), static_cast<int>(next));
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto),
						  static_cast<int>(state.currentMode));
}

static void testRadioFallbackState_recordSuccess_resetsFailures()
{
	RadioFallbackState state;
	RadioMode next = RadioMode::Auto;
	const bool weak = true;

	state.recordFailure(weak, next);  // 1 échec
	TEST_ASSERT_EQUAL_UINT8(1U, state.consecutiveFailures);

	state.recordSuccess();
	TEST_ASSERT_EQUAL_UINT8(0U, state.consecutiveFailures);
	// Le mode reste inchangé après recordSuccess
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto),
						  static_cast<int>(state.currentMode));
}

static void testRadioFallbackState_recordSuccess_doesNotChangeMode()
{
	RadioFallbackState state;
	state.currentMode = RadioMode::Wcdma3G;
	state.recordSuccess();
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Wcdma3G),
						  static_cast<int>(state.currentMode));
}

static void testRadioFallbackState_fullCycle_weakLte()
{
	// Cycle complet : Auto → 3G → Auto (sans jamais descendre en 2G)
	RadioFallbackState state;
	RadioMode next = RadioMode::Auto;

	// Auto → 3G (2 échecs weak)
	state.recordFailure(true, next);
	bool s = state.recordFailure(true, next);
	TEST_ASSERT_TRUE(s);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Wcdma3G), static_cast<int>(next));

	// 3G → Auto (3 échecs non-weak, le modem est en 3G maintenant)
	state.recordFailure(false, next);
	state.recordFailure(false, next);
	s = state.recordFailure(false, next);
	TEST_ASSERT_TRUE(s);
	TEST_ASSERT_EQUAL_INT(static_cast<int>(RadioMode::Auto), static_cast<int>(next));
}

// ---------------------------------------------------------------------------
// radioModeLabel
// ---------------------------------------------------------------------------

static void testRadioModeLabel()
{
	TEST_ASSERT_EQUAL_STRING("AUTO", radioModeLabel(RadioMode::Auto));
	TEST_ASSERT_EQUAL_STRING("3G_WCDMA", radioModeLabel(RadioMode::Wcdma3G));
}

// ---------------------------------------------------------------------------
// Point d'entrée Unity
// ---------------------------------------------------------------------------

void setUp() {}
void tearDown() {}

int main(int /*argc*/, char** /*argv*/)
{
	UNITY_BEGIN();

	// parseLteRsrpTenthsDbm — parsing valide
	RUN_TEST(testParseLteRsrpTenthsDbm_valid_negative);
	RUN_TEST(testParseLteRsrpTenthsDbm_weak_signal);
	RUN_TEST(testParseLteRsrpTenthsDbm_good_signal);
	RUN_TEST(testParseLteRsrpTenthsDbm_response_with_prefix_whitespace);

	// parseLteRsrpTenthsDbm — cas d'échec
	RUN_TEST(testParseLteRsrpTenthsDbm_notLte_wcdma);
	RUN_TEST(testParseLteRsrpTenthsDbm_notLte_gsm);
	RUN_TEST(testParseLteRsrpTenthsDbm_nullptr);
	RUN_TEST(testParseLteRsrpTenthsDbm_empty_string);
	RUN_TEST(testParseLteRsrpTenthsDbm_malformed_too_few_fields);
	RUN_TEST(testParseLteRsrpTenthsDbm_malformed_non_numeric_rsrp);

	// isWeakLteSignal
	RUN_TEST(testIsWeakLteSignal_belowThreshold);
	RUN_TEST(testIsWeakLteSignal_atThreshold);
	RUN_TEST(testIsWeakLteSignal_aboveThreshold);
	RUN_TEST(testIsWeakLteSignal_goodSignal);
	RUN_TEST(testIsWeakLteSignal_notLte_alwaysFalse);
	RUN_TEST(testIsWeakLteSignal_customThreshold);

	// RadioFallbackState
	RUN_TEST(testRadioFallbackState_initialState);
	RUN_TEST(testRadioFallbackSequence_weakLte_triggersAt2Failures);
	RUN_TEST(testRadioFallbackSequence_3G_to_Auto);
	RUN_TEST(testRadioFallbackState_recordSuccess_resetsFailures);
	RUN_TEST(testRadioFallbackState_recordSuccess_doesNotChangeMode);
	RUN_TEST(testRadioFallbackState_fullCycle_weakLte);

	// radioModeLabel
	RUN_TEST(testRadioModeLabel);

	return UNITY_END();
}

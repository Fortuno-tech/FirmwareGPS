// test/test_apn_resolver/test_apn_resolver.cpp
// Tests unitaires natifs pour apn_resolver.hpp (detection operateur & APN)

#include <unity.h>

#include "app/connectivity_task/apn_resolver.hpp"

using fortico::app::apn_resolver::OperatorApnProfile;
using fortico::app::apn_resolver::parsePlmnFromCpsi;
using fortico::app::apn_resolver::parsePlmnFromImsi;
using fortico::app::apn_resolver::resolveOperatorProfile;
using fortico::app::apn_resolver::selectApn;

void setUp() {}
void tearDown() {}

static void testParsePlmnFromCpsi_wcdmaTelma()
{
	const char* cpsi =
		"+CPSI: WCDMA,Online,646-04,0x0000,234621,WCDMA IMT 2000,54,10562,0,3.5,96,0,0,500\r\n";
	char plmn[16]{};
	TEST_ASSERT_TRUE(parsePlmnFromCpsi(cpsi, plmn, sizeof(plmn)));
	TEST_ASSERT_EQUAL_STRING("646-04", plmn);
}

static void testParsePlmnFromCpsi_lteOrange()
{
	const char* cpsi =
		"+CPSI: LTE,Online,646-02,0xA80B,107012907,227,EUTRAN-BAND1,124,3,3,-87,-1010,-807,15\r\n";
	char plmn[16]{};
	TEST_ASSERT_TRUE(parsePlmnFromCpsi(cpsi, plmn, sizeof(plmn)));
	TEST_ASSERT_EQUAL_STRING("646-02", plmn);
}

static void testParsePlmnFromCpsi_noService()
{
	const char* cpsi = "+CPSI: NO SERVICE,Online\r\n";
	char plmn[16]{};
	TEST_ASSERT_FALSE(parsePlmnFromCpsi(cpsi, plmn, sizeof(plmn)));
}

static void testParsePlmnFromCpsi_zeroPlmnRejected()
{
	const char* cpsi = "+CPSI: GSM,Online,000-00,0x0000,0,0\r\n";
	char plmn[16]{};
	TEST_ASSERT_FALSE(parsePlmnFromCpsi(cpsi, plmn, sizeof(plmn)));
}

static void testParsePlmnFromImsi_airtelMadagascar()
{
	const char* cimi = "AT+CIMI\r\n646011234567890\r\n\r\nOK\r\n";
	char plmn[16]{};
	TEST_ASSERT_TRUE(parsePlmnFromImsi(cimi, plmn, sizeof(plmn)));
	TEST_ASSERT_EQUAL_STRING("646-01", plmn);
}

static void testParsePlmnFromImsi_orangeMadagascar()
{
	const char* cimi = "646029876543210\r\nOK\r\n";
	char plmn[16]{};
	TEST_ASSERT_TRUE(parsePlmnFromImsi(cimi, plmn, sizeof(plmn)));
	TEST_ASSERT_EQUAL_STRING("646-02", plmn);
}

static void testParsePlmnFromImsi_invalidShortNumber()
{
	const char* cimi = "AT+CIMI\r\n12345\r\nOK\r\n";
	char plmn[16]{};
	TEST_ASSERT_FALSE(parsePlmnFromImsi(cimi, plmn, sizeof(plmn)));
}

static void testResolveOperatorProfile_knownMadagascarOperators()
{
	const OperatorApnProfile airtel = resolveOperatorProfile("646-01", "internet");
	TEST_ASSERT_EQUAL_STRING("Airtel Madagascar", airtel.operatorName);
	TEST_ASSERT_EQUAL_STRING("internet.mg.airtel.com", selectApn(airtel, 0U));
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(airtel, 1U));
	TEST_ASSERT_EQUAL_STRING("internet.mg.airtel.com", selectApn(airtel, 2U));

	const OperatorApnProfile orange = resolveOperatorProfile("646-02", "internet");
	TEST_ASSERT_EQUAL_STRING("Orange Madagascar", orange.operatorName);
	TEST_ASSERT_EQUAL_STRING("orangenet", selectApn(orange, 0U));
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(orange, 1U));

	const OperatorApnProfile telma = resolveOperatorProfile("646-04", "internet");
	TEST_ASSERT_EQUAL_STRING("Yas/Telma Madagascar", telma.operatorName);
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(telma, 0U));
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(telma, 1U));
}

static void testResolveOperatorProfile_unknownFallsBackToDefault()
{
	const OperatorApnProfile unknown = resolveOperatorProfile("208-01", "internet");
	TEST_ASSERT_EQUAL_STRING("208-01", unknown.plmn);
	TEST_ASSERT_EQUAL_STRING("Generique", unknown.operatorName);
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(unknown, 0U));
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(unknown, 1U));

	const OperatorApnProfile empty = resolveOperatorProfile("", "internet");
	TEST_ASSERT_EQUAL_STRING("unknown", empty.plmn);
	TEST_ASSERT_EQUAL_STRING("internet", selectApn(empty, 0U));
}

int main()
{
	UNITY_BEGIN();
	RUN_TEST(testParsePlmnFromCpsi_wcdmaTelma);
	RUN_TEST(testParsePlmnFromCpsi_lteOrange);
	RUN_TEST(testParsePlmnFromCpsi_noService);
	RUN_TEST(testParsePlmnFromCpsi_zeroPlmnRejected);
	RUN_TEST(testParsePlmnFromImsi_airtelMadagascar);
	RUN_TEST(testParsePlmnFromImsi_orangeMadagascar);
	RUN_TEST(testParsePlmnFromImsi_invalidShortNumber);
	RUN_TEST(testResolveOperatorProfile_knownMadagascarOperators);
	RUN_TEST(testResolveOperatorProfile_unknownFallsBackToDefault);
	return UNITY_END();
}

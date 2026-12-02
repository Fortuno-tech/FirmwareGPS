#include <unity.h>
#include <cstring>

#include "config/security_config.h"
#include "services/security/security_service.h"
#include "services/security/provisioning_service.h"
#include "services/security/ota_key_store.h"
#include "mocks/mock_nvs_driver.h"

using namespace fortico;

namespace {

test::MockNvsDriver g_mockNvs;

void seedProvisioningRecord(bool includeMarker, uint32_t markerValue)
{
    uint8_t rootKey[services::ProvisioningService::RootKeySize] = {0xA1U};
    uint8_t otaKey[services::ProvisioningService::OtaPubKeySize] = {0xB2U};
    uint8_t encryptedCredentials[
        services::SecurityService::GcmNonceSize +
        sizeof(types::MqttCredentials) +
        services::SecurityService::GcmTagSize] = {};

    TEST_ASSERT_TRUE(g_mockNvs.open(security::NVS_NAMESPACE, false));
    TEST_ASSERT_TRUE(g_mockNvs.putBlob(
        security::NVS_KEY_SECURITY_ROOT, rootKey, sizeof(rootKey)));
    TEST_ASSERT_TRUE(g_mockNvs.putBlob(
        security::NVS_KEY_MQTT_CREDS, encryptedCredentials,
        sizeof(encryptedCredentials)));
    TEST_ASSERT_TRUE(g_mockNvs.putBlob(
        security::NVS_KEY_OTA_PUBKEY, otaKey, sizeof(otaKey)));
    TEST_ASSERT_TRUE(g_mockNvs.putString(
        security::NVS_KEY_DEVICE_ID, "ESP32_TEST_DEVICE"));
    TEST_ASSERT_TRUE(g_mockNvs.putString(
        security::NVS_KEY_VEHICLE_ID, "VEHICLE_TEST"));
    if (includeMarker) {
        TEST_ASSERT_TRUE(g_mockNvs.putUInt32(
            security::NVS_KEY_PROVISIONING_COMPLETE, markerValue));
    }
    g_mockNvs.close();
}

}  // namespace

void setUp() {
    g_mockNvs = test::MockNvsDriver();
}

void tearDown() {}

void test_security_start_fails_when_not_provisioned() {
    services::SecurityService security(g_mockNvs);
    TEST_ASSERT_FALSE(security.start());
    TEST_ASSERT_FALSE(security.isRunning());
}

void test_security_provision_root_key_success() {
    services::SecurityService security(g_mockNvs);
    uint8_t rootKey[32] = {0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
                           0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
                           0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18,
                           0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20};

    TEST_ASSERT_TRUE(security.provisionRootKey(rootKey, sizeof(rootKey)));
    TEST_ASSERT_TRUE(security.isRunning());
}

void test_security_provision_root_key_prevents_double_provision() {
    services::SecurityService security(g_mockNvs);
    uint8_t rootKey[32] = {0xAA};
    uint8_t rootKey2[32] = {0xBB};

    TEST_ASSERT_TRUE(security.provisionRootKey(rootKey, sizeof(rootKey)));

    // Second provisioning attempt must be rejected to prevent overwriting root key
    services::SecurityService security2(g_mockNvs);
    TEST_ASSERT_FALSE(security2.provisionRootKey(rootKey2, sizeof(rootKey2)));
}

void test_security_device_id_store_and_load() {
    services::SecurityService security(g_mockNvs);
    uint8_t rootKey[32] = {0x01};
    TEST_ASSERT_TRUE(security.provisionRootKey(rootKey, sizeof(rootKey)));

    const char* devId = "FORTICO-TEST-123";
    TEST_ASSERT_TRUE(security.storeDeviceId(devId));

    char loadedId[32] = {};
    TEST_ASSERT_TRUE(security.loadDeviceId(loadedId, sizeof(loadedId)));
    TEST_ASSERT_EQUAL_STRING(devId, loadedId);
}

void test_provisioning_service_hex_to_bytes() {
    const char* hex = "0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f20";
    uint8_t bytes[32] = {};
    TEST_ASSERT_TRUE(services::ProvisioningService::hexToBytes(hex, bytes, sizeof(bytes)));
    TEST_ASSERT_EQUAL_HEX8(0x01, bytes[0]);
    TEST_ASSERT_EQUAL_HEX8(0x10, bytes[15]);
    TEST_ASSERT_EQUAL_HEX8(0x20, bytes[31]);

    // Invalid hex length
    TEST_ASSERT_FALSE(services::ProvisioningService::hexToBytes("123", bytes, sizeof(bytes)));
}

void test_ota_key_store() {
    services::OtaKeyStore otaStore(g_mockNvs);
    TEST_ASSERT_FALSE(otaStore.hasPublicKey());

    uint8_t pubKey[32] = {0xDE, 0xAD, 0xBE, 0xEF};
    TEST_ASSERT_TRUE(otaStore.storePublicKey(pubKey));
    TEST_ASSERT_TRUE(otaStore.hasPublicKey());

    uint8_t loadedKey[32] = {};
    TEST_ASSERT_TRUE(otaStore.loadPublicKey(loadedKey));
    TEST_ASSERT_EQUAL_MEMORY(pubKey, loadedKey, 32);
}

void test_provisioning_service_base64_decode() {
    uint8_t buffer[64] = {};
    std::size_t outLen = sizeof(buffer);

    // Test 1: "QUJD" -> "ABC"
    TEST_ASSERT_TRUE(services::ProvisioningService::base64Decode("QUJD", 4, buffer, outLen));
    TEST_ASSERT_EQUAL_UINT32(3, outLen);
    TEST_ASSERT_EQUAL_UINT8('A', buffer[0]);
    TEST_ASSERT_EQUAL_UINT8('B', buffer[1]);
    TEST_ASSERT_EQUAL_UINT8('C', buffer[2]);

    // Test 2: "QQ==" -> "A"
    outLen = sizeof(buffer);
    TEST_ASSERT_TRUE(services::ProvisioningService::base64Decode("QQ==", 4, buffer, outLen));
    TEST_ASSERT_EQUAL_UINT32(1, outLen);
    TEST_ASSERT_EQUAL_UINT8('A', buffer[0]);

    // Test 3: "QUI=" -> "AB"
    outLen = sizeof(buffer);
    TEST_ASSERT_TRUE(services::ProvisioningService::base64Decode("QUI=", 4, buffer, outLen));
    TEST_ASSERT_EQUAL_UINT32(2, outLen);
    TEST_ASSERT_EQUAL_UINT8('A', buffer[0]);
    TEST_ASSERT_EQUAL_UINT8('B', buffer[1]);

    // Test 4: Trailing whitespace / newlines
    outLen = sizeof(buffer);
    TEST_ASSERT_TRUE(services::ProvisioningService::base64Decode("QUJD\r\n", 6, buffer, outLen));
    TEST_ASSERT_EQUAL_UINT32(3, outLen);

    // Test 5: Invalid length
    outLen = sizeof(buffer);
    TEST_ASSERT_FALSE(services::ProvisioningService::base64Decode("QUJ", 3, buffer, outLen));

    // Test 6: Invalid character
    outLen = sizeof(buffer);
    TEST_ASSERT_FALSE(services::ProvisioningService::base64Decode("QU*D", 4, buffer, outLen));

    // Test 7: Buffer too small
    outLen = 2;
    TEST_ASSERT_FALSE(services::ProvisioningService::base64Decode("QUJD", 4, buffer, outLen));
}

void test_provisioning_service_certificate_validation() {
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provService(security, g_mockNvs, nullptr);

    // Reject wrong expected size
    TEST_ASSERT_FALSE(provService.installModemCertificate(
        services::ProvisioningService::MqttCaCertFileName, 100, "QUJD"));

    // Reject invalid base64
    TEST_ASSERT_FALSE(provService.installModemCertificate(
        services::ProvisioningService::MqttCaCertFileName,
        services::ProvisioningService::ExpectedMqttCaCertSize,
        "not-valid-base64!"));
}

void test_provisioning_requires_complete_configuration() {
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provisioning(security, g_mockNvs);

    TEST_ASSERT_TRUE(g_mockNvs.open(security::NVS_NAMESPACE, false));
    uint8_t rootKey[services::ProvisioningService::RootKeySize] = {0xA1U};
    TEST_ASSERT_TRUE(g_mockNvs.putBlob(
        security::NVS_KEY_SECURITY_ROOT, rootKey, sizeof(rootKey)));
    g_mockNvs.close();
    TEST_ASSERT_FALSE(provisioning.isProvisioned());
}

void test_provisioning_accepts_complete_legacy_record() {
    seedProvisioningRecord(false, 0U);
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provisioning(security, g_mockNvs);

    TEST_ASSERT_TRUE(provisioning.isProvisioned());
}

void test_pending_modem_certificate_staging_access() {
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provisioning(security, g_mockNvs);

    TEST_ASSERT_FALSE(provisioning.hasPendingModemCertificate());
    TEST_ASSERT_TRUE(g_mockNvs.open(security::NVS_NAMESPACE, false));
    TEST_ASSERT_TRUE(g_mockNvs.putString(
        security::NVS_KEY_PENDING_MODEM_CERT, "QUJD"));
    g_mockNvs.close();

    TEST_ASSERT_TRUE(provisioning.hasPendingModemCertificate());
    char certificate[8]{};
    TEST_ASSERT_TRUE(provisioning.loadPendingModemCertificate(
        certificate, sizeof(certificate)));
    TEST_ASSERT_EQUAL_STRING("QUJD", certificate);
    TEST_ASSERT_TRUE(provisioning.clearPendingModemCertificate());
    TEST_ASSERT_FALSE(provisioning.hasPendingModemCertificate());
}

void test_provisioning_rejects_invalid_commit_marker() {
    seedProvisioningRecord(
        true, security::NVS_PROVISIONING_COMPLETE_MAGIC + 1U);
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provisioning(security, g_mockNvs);

    TEST_ASSERT_FALSE(provisioning.isProvisioned());
}

void test_boot_security_state() {
    TEST_ASSERT_TRUE(fortico::security::bootSecurityStateOk(true, true));
    TEST_ASSERT_FALSE(fortico::security::bootSecurityStateOk(false, true));
    TEST_ASSERT_FALSE(fortico::security::bootSecurityStateOk(true, false));
    TEST_ASSERT_FALSE(fortico::security::bootSecurityStateOk(false, false));
}

void test_reprovisioning_blocked_until_cleared() {
    seedProvisioningRecord(
        true, security::NVS_PROVISIONING_COMPLETE_MAGIC);
    services::SecurityService security(g_mockNvs);
    services::ProvisioningService provisioning(security, g_mockNvs);

    TEST_ASSERT_TRUE(provisioning.isProvisioned());

    // Double provisioning must be rejected while provisioned state is intact.
    const uint8_t rootKey[services::ProvisioningService::RootKeySize] = {0x11U};
    const uint8_t otaKey[services::ProvisioningService::OtaPubKeySize] = {0x22U};
    types::MqttCredentials creds{};
    std::strncpy(creds.clientId, "FRT-000002", sizeof(creds.clientId) - 1U);
    std::strncpy(creds.username, "user2", sizeof(creds.username) - 1U);
    std::strncpy(creds.password, "pass2", sizeof(creds.password) - 1U);
    char validCertB64[2590]{};
    // Even before cert validation or after it, already-provisioned returns false.
    TEST_ASSERT_FALSE(provisioning.provisionDevice(
        rootKey, sizeof(rootKey), otaKey, sizeof(otaKey),
        creds, "FRT-000002", "FRT-000002", validCertB64));

    // Clearing provisioning resets the provisioned flag so a new cycle can start.
    TEST_ASSERT_TRUE(security.clearProvisioning());
    TEST_ASSERT_FALSE(provisioning.isProvisioned());
}

int main() {
    UNITY_BEGIN();

    RUN_TEST(test_security_start_fails_when_not_provisioned);
    RUN_TEST(test_security_provision_root_key_success);
    RUN_TEST(test_security_provision_root_key_prevents_double_provision);
    RUN_TEST(test_security_device_id_store_and_load);
    RUN_TEST(test_provisioning_service_hex_to_bytes);
    RUN_TEST(test_provisioning_service_base64_decode);
    RUN_TEST(test_provisioning_service_certificate_validation);
    RUN_TEST(test_provisioning_requires_complete_configuration);
    RUN_TEST(test_provisioning_accepts_complete_legacy_record);
    RUN_TEST(test_pending_modem_certificate_staging_access);
    RUN_TEST(test_provisioning_rejects_invalid_commit_marker);
    RUN_TEST(test_ota_key_store);
    RUN_TEST(test_boot_security_state);
    RUN_TEST(test_reprovisioning_blocked_until_cleared);

    return UNITY_END();
}


#include <cstring>

#include <unity.h>

#include "services/storage/storage_paths.h"

namespace {

class FakeSdDriver final : public fortico::interfaces::ISdDriver {
public:
    bool exists(const char* path) override
    {
        for (std::size_t i = 0U; i < directoryCount; ++i) {
            if (std::strcmp(directories[i], path) == 0) return true;
        }
        return false;
    }

    bool createDirectory(const char* path) override
    {
        if (directoryCount >= DirectoryCapacity) return false;
        directories[directoryCount++] = path;
        return true;
    }

    bool append(const char*, const void*, std::size_t) override { return false; }
    bool read(const char*, void*, std::size_t, std::size_t&) override { return false; }
    bool write(const char*, const void*, std::size_t) override { return false; }
    bool remove(const char*) override { return false; }
    bool flush() override { return false; }
    std::uint64_t fileSize(const char*) override { return 0U; }

    static constexpr std::size_t DirectoryCapacity = 16U;
    const char* directories[DirectoryCapacity]{};
    std::size_t directoryCount = 0U;
};

void testLogTagsSelectDomainFiles()
{
    using namespace fortico::storage;

    TEST_ASSERT_EQUAL_STRING(
        kMqttLogPath,
        textLogDestinationForLine("[      10][INFO ][MQTT] connected").path);
    TEST_ASSERT_EQUAL_STRING(
        kGpsLogPath,
        textLogDestinationForLine("[      10][INFO ][TRACKING] fix").path);
    TEST_ASSERT_EQUAL_STRING(
        kNetworkLogPath,
        textLogDestinationForLine("[      10][WARN ][SIM7600] timeout").path);
    TEST_ASSERT_EQUAL_STRING(
        kSystemLogPath,
        textLogDestinationForLine("[      10][INFO ][SYSCTRL] started").path);
}

void testRfidAndStorageTagsUseDedicatedFiles()
{
    using namespace fortico::storage;

    TEST_ASSERT_EQUAL_STRING(
        kRfidLogPath,
        textLogDestinationForLine("[      10][INFO ][RFID] badge").path);
    TEST_ASSERT_EQUAL_STRING(
        kStorageLogPath,
        textLogDestinationForLine("[      10][ERROR][STORAGE] unavailable").path);
    TEST_ASSERT_EQUAL_STRING(
        kSecurityLogPath,
        textLogDestinationForLine("[      10][WARN ][SECURITY] denied").path);
    TEST_ASSERT_EQUAL_STRING(
        kTelemetryLogPath,
        textLogDestinationForLine("[      10][INFO ][TELEMETRY] snapshot").path);
    TEST_ASSERT_EQUAL_STRING(
        kFuelLogPath,
        textLogDestinationForLine("[      10][INFO ][FUEL] liters=20").path);
    TEST_ASSERT_EQUAL_STRING(
        kBatteryLogPath,
        textLogDestinationForLine("[      10][INFO ][POWER] battery").path);
    TEST_ASSERT_EQUAL_STRING(
        kBatteryLogPath,
        textLogDestinationForLine("[      10][INFO ][BATTERY] battery").path);
    TEST_ASSERT_EQUAL_STRING(
        kButtonLogPath,
        textLogDestinationForLine("[      10][WARN ][BUTTON] SOS pressed").path);
    TEST_ASSERT_EQUAL_STRING(
        kLedLogPath,
        textLogDestinationForLine("[      10][INFO ][LED] indicator pattern=sos").path);
}

void testMalformedLogLineUsesGeneralLogFile()
{
    using namespace fortico::storage;

    TEST_ASSERT_EQUAL_STRING(kTextLogPath, textLogDestinationForLine(nullptr).path);
    TEST_ASSERT_EQUAL_STRING(kTextLogPath, textLogDestinationForLine("invalid").path);
    TEST_ASSERT_EQUAL_STRING(
        kTextLogPath,
        textLogDestinationForLine("[10][INFO ][GPS missing-close").path);
}

void testLogDirectoriesAreCreatedOnce()
{
    FakeSdDriver driver;

    TEST_ASSERT_TRUE(fortico::storage::ensureLogDirectories(driver));
    TEST_ASSERT_EQUAL_UINT32(2U, driver.directoryCount);
    TEST_ASSERT_TRUE(driver.exists(fortico::storage::kRootDir));
    TEST_ASSERT_TRUE(driver.exists(fortico::storage::kLogDir));

    TEST_ASSERT_TRUE(fortico::storage::ensureLogDirectories(driver));
    TEST_ASSERT_EQUAL_UINT32(2U, driver.directoryCount);

    const auto mqttDestination = fortico::storage::textLogDestinationForLine(
        "[      10][INFO ][MQTT] connected");
    TEST_ASSERT_TRUE(
        fortico::storage::ensureTextLogDirectory(driver, mqttDestination));
    TEST_ASSERT_TRUE(driver.exists(fortico::storage::kMqttDir));
    TEST_ASSERT_EQUAL_UINT32(3U, driver.directoryCount);
    TEST_ASSERT_TRUE(
        fortico::storage::ensureTextLogDirectory(driver, mqttDestination));
    TEST_ASSERT_EQUAL_UINT32(3U, driver.directoryCount);
}

void testLogDirectoryCacheTracksTheCurrentTag()
{
    FakeSdDriver driver;
    const char* currentDirectory = nullptr;
    const auto systemDestination =
        fortico::storage::textLogDestinationForLine(
            "[      10][INFO ][SYSCTRL] started");
    const auto ledDestination = fortico::storage::textLogDestinationForLine(
        "[      11][INFO ][LED] indicator pattern=wait_badge");

    TEST_ASSERT_TRUE(
        fortico::storage::ensureTextLogDirectoryForDestination(
            driver, systemDestination, currentDirectory));
    TEST_ASSERT_EQUAL_STRING(
        fortico::storage::kSystemDir, currentDirectory);
    TEST_ASSERT_TRUE(
        fortico::storage::ensureTextLogDirectoryForDestination(
            driver, ledDestination, currentDirectory));
    TEST_ASSERT_EQUAL_STRING(fortico::storage::kLedDir, currentDirectory);

    TEST_ASSERT_TRUE(driver.exists(fortico::storage::kSystemDir));
    TEST_ASSERT_TRUE(driver.exists(fortico::storage::kLedDir));
    TEST_ASSERT_EQUAL_UINT32(3U, driver.directoryCount);
}

}  // namespace

void setUp() {}
void tearDown() {}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(testLogTagsSelectDomainFiles);
    RUN_TEST(testRfidAndStorageTagsUseDedicatedFiles);
    RUN_TEST(testMalformedLogLineUsesGeneralLogFile);
    RUN_TEST(testLogDirectoriesAreCreatedOnce);
    RUN_TEST(testLogDirectoryCacheTracksTheCurrentTag);
    return UNITY_END();
}

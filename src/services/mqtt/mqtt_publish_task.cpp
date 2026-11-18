#include "services/mqtt/mqtt_publish_task.h"

#include "config/logging_config.h"
#include "config/task_config.h"
#include "app/connectivity_task/network_wait_policy.hpp"
#include "core/diagnostics/task_runtime_diagnostics.h"
#include "core/watchdog/watchdog_diagnostics.h"
#include "utils/timer_utils.h"

#ifdef ESP32_TARGET
#include <Arduino.h>
#endif

namespace fortico {
namespace services {

#ifdef ESP32_TARGET
namespace {

TickType_t delayTicksAtLeastOnce(uint32_t delayMs)
{
    const TickType_t ticks = pdMS_TO_TICKS(delayMs);
    return ticks == 0U ? 1U : ticks;
}

}  // namespace
#endif

MqttPublishTask::MqttPublishTask(MqttPublishQueue& queue,
                                 TelemetryOutbox& outbox,
                                 middleware::CellularMqttClient& client,
                                                                 core::Logger& logger,
                                                                 MqttCommandHandler& commandHandler,
                                                                 MqttTelemetrySink& telemetrySink)
        : _queue(queue), _outbox(outbox), _client(client), _logger(logger),
            _commandHandler(commandHandler), _telemetrySink(telemetrySink),
            _watchdog(nullptr), _pendingTelemetry{}, _hasPendingTelemetry(false),
            _pendingGeneral{}, _hasPendingGeneral(false), _outboxReady(false),
            _lastOutboxAttemptMs(0U), _lastTelemetryReplayMs(0U),
            _lastGeneralPublishAttemptMs(0U), _lastLatestPublishAttemptMs(0U),
            _outboxCooperationCount(0U),
            _outboxPauseTotalMs(0U), _outboxPauseMaxMs(0U)
#ifdef ESP32_TARGET
      , _taskHandle(nullptr), _startGate(xSemaphoreCreateBinary())
#endif
{
}

void MqttPublishTask::setWatchdog(core::Watchdog* watchdog) {
    _watchdog = watchdog;
}

bool MqttPublishTask::start()
{
#ifdef ESP32_TARGET
    if (_taskHandle != nullptr || _startGate == nullptr) return false;
    (void)xSemaphoreTake(_startGate, 0U);
    if (xTaskCreatePinnedToCore(
               &MqttPublishTask::taskEntry,
               "MqttPublishTask",
               tasks::MQTT_SERVICE_TASK_STACK_WORDS,
               this,
               tasks::MQTT_SERVICE_TASK_PRIORITY,
               &_taskHandle,
               tasks::CORE_NETWORK) != pdTRUE) {
        _taskHandle = nullptr;
        return false;
    }
    core::reportTaskRuntimeConfiguration("MqttPublishTask", tasks::CORE_NETWORK,
                                         tasks::MQTT_SERVICE_TASK_PRIORITY,
                                         _taskHandle);
    if (_watchdog != nullptr &&
        !_watchdog->registerTask(_taskHandle, "MqttPublishTask")) {
        vTaskDelete(_taskHandle);
        _taskHandle = nullptr;
        return false;
    }
    (void)xSemaphoreGive(_startGate);
    return true;
#else
    return false;
#endif
}

void MqttPublishTask::stop()
{
#ifdef ESP32_TARGET
    if (_taskHandle != nullptr) {
        const TaskHandle_t task = _taskHandle;
        if (_watchdog != nullptr) {
            (void)_watchdog->unregisterTask(task);
        }
        vTaskDelete(task);
        _taskHandle = nullptr;
    }
#endif
}

bool MqttPublishTask::hasPendingLatestChannel(const char* channel)
{
    return _queue.hasLatestTelemetry(channel);
}

#ifdef ESP32_TARGET
void MqttPublishTask::taskEntry(void* context)
{
    static_cast<MqttPublishTask*>(context)->run();
}

void MqttPublishTask::cooperateWithOutbox(void* context)
{
    MqttPublishTask* task = static_cast<MqttPublishTask*>(context);
    if (task->_watchdog != nullptr) {
        task->_watchdog->feed(xTaskGetCurrentTaskHandle());
    }
    const uint32_t pauseStartMs = utils::Timer::millis();
#ifdef ESP32_TARGET
    vTaskDelay(delayTicksAtLeastOnce(5U));
#else
    vTaskDelay(1U);
#endif
    const uint32_t pauseMs = utils::Timer::millis() - pauseStartMs;
    ++task->_outboxCooperationCount;
    task->_outboxPauseTotalMs += pauseMs;
    if (pauseMs > task->_outboxPauseMaxMs) {
        task->_outboxPauseMaxMs = pauseMs;
    }
}

void MqttPublishTask::run()
{
    if (_startGate == nullptr ||
        xSemaphoreTake(_startGate,
            pdMS_TO_TICKS(
                fortico::app::network_wait::kWorkerStartupTimeoutMs)) != pdTRUE) {
        if (_watchdog != nullptr) {
            (void)_watchdog->unregisterTask(xTaskGetCurrentTaskHandle());
        }
        _taskHandle = nullptr;
        vTaskDelete(nullptr);
        return;
    }
    _outbox.setCooperativeCallback(&MqttPublishTask::cooperateWithOutbox, this);
    const auto checkpoint = [this]() {
        if (_watchdog != nullptr) {
            _watchdog->feed(xTaskGetCurrentTaskHandle());
        }
#ifdef ESP32_TARGET
        vTaskDelay(delayTicksAtLeastOnce(2U));
#else
        vTaskDelay(1U);
#endif
    };
    uint64_t lastOutboxTraceMs = 0U;
    uint64_t lastEnqueueTraceMs = 0U;
    uint64_t lastPublishTraceMs = 0U;
    const auto traceDue = [](uint64_t& lastTraceMs, uint64_t nowMs) {
        if (!logging::ENABLE_HOT_PATH_PERF_LOGS ||
            nowMs - lastTraceMs < 1000U) return false;
        lastTraceMs = nowMs;
        return true;
    };
    for (;;) {
        if (_watchdog != nullptr) {
            _watchdog->feed(xTaskGetCurrentTaskHandle());
        }

        drivers::MqttIncomingMessage incoming{};
        forticoMqttPublishBreadcrumb =
            core::watchdog_diagnostics::MQTT_POLL_INCOMING;
        const uint64_t pollStartMs = utils::Timer::millis();
        const bool hasIncoming = _client.pollIncoming(incoming);
        const uint64_t pollDurationMs = utils::Timer::millis() - pollStartMs;
        if (logging::ENABLE_HOT_PATH_PERF_LOGS && pollDurationMs >= 100U) {
            Serial.printf("[MQTT][TRACE] pollIncoming duration=%llu result=%s\n",
                          static_cast<unsigned long long>(pollDurationMs),
                          hasIncoming ? "message" : "empty");
        }
        if (hasIncoming) {
            _logger.info(logging::TAG_MQTT,
                         "[MQTT][RX] message topic=%s payload_len=%u",
                         incoming.topic,
                         static_cast<unsigned int>(incoming.payloadLength));
            _commandHandler.handle(incoming);
        }
        checkpoint();

        uint64_t nowMs = utils::Timer::millis();
        if (!_outboxReady && nowMs - _lastOutboxAttemptMs >= 1000U) {
            forticoMqttPublishBreadcrumb =
                core::watchdog_diagnostics::MQTT_OUTBOX_BEGIN;
            bool traceOutbox = traceDue(lastOutboxTraceMs, nowMs);
            if (traceOutbox) {
                Serial.println(F("[MQTT][TRACE] outbox.begin START"));
            }
            const uint64_t outboxStartMs = nowMs;
            _outboxCooperationCount = 0U;
            _outboxPauseTotalMs = 0U;
            _outboxPauseMaxMs = 0U;
            const OutboxResult beginResult = _outbox.begin();
            nowMs = utils::Timer::millis();
            _lastOutboxAttemptMs = nowMs;
            if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
                _logger.debug(logging::TAG_MQTT,
                              "[OUTBOX][METRICS] op=begin callbacks=%lu pause_total_ms=%lu pause_max_ms=%lu",
                              static_cast<unsigned long>(_outboxCooperationCount),
                              static_cast<unsigned long>(_outboxPauseTotalMs),
                              static_cast<unsigned long>(_outboxPauseMaxMs));
            }
            if (traceOutbox) {
                Serial.printf("[MQTT][TRACE] outbox.begin END duration=%llu result=%u\n",
                              static_cast<unsigned long long>(
                                  nowMs - outboxStartMs),
                              static_cast<unsigned int>(beginResult));
            }
            checkpoint();
            _outboxReady = beginResult == OutboxResult::OK ||
                           beginResult == OutboxResult::RECOVERED;
            if (beginResult == OutboxResult::RECOVERED) {
                _logger.warn(logging::TAG_MQTT,
                             "[TELEMETRY][WARN] outbox metadata recovered from retained records");
            } else if (!_outboxReady) {
                _logger.error(logging::TAG_MQTT,
                              "[TELEMETRY][ERROR] outbox initialization failed result=%u",
                              static_cast<unsigned int>(beginResult));
            }
        }

        if (!_hasPendingTelemetry &&
            _queue.receiveTelemetry(_pendingTelemetry)) {
            _hasPendingTelemetry = true;
        }
        if (_outboxReady && _hasPendingTelemetry &&
            nowMs - _lastOutboxAttemptMs >= 1000U) {
            forticoMqttPublishBreadcrumb =
                core::watchdog_diagnostics::MQTT_OUTBOX_ENQUEUE;
            uint64_t sequence = 0U;
            bool traceEnqueue =
                traceDue(lastEnqueueTraceMs, utils::Timer::millis());
            const uint64_t enqueueStartMs = utils::Timer::millis();
            if (traceEnqueue) {
                Serial.println(F("[MQTT][TRACE] outbox.enqueue START"));
            }
            _outboxCooperationCount = 0U;
            _outboxPauseTotalMs = 0U;
            _outboxPauseMaxMs = 0U;
            const OutboxResult enqueueResult = _outbox.enqueue(
                _pendingTelemetry.topic,
                reinterpret_cast<const uint8_t*>(_pendingTelemetry.payload),
                _pendingTelemetry.length, sequence);
            nowMs = utils::Timer::millis();
            _lastOutboxAttemptMs = nowMs;
            if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
                _logger.debug(logging::TAG_MQTT,
                              "[OUTBOX][METRICS] op=enqueue callbacks=%lu pause_total_ms=%lu pause_max_ms=%lu",
                              static_cast<unsigned long>(_outboxCooperationCount),
                              static_cast<unsigned long>(_outboxPauseTotalMs),
                              static_cast<unsigned long>(_outboxPauseMaxMs));
            }
            if (traceEnqueue) {
                Serial.printf("[MQTT][TRACE] outbox.enqueue END duration=%llu result=%u\n",
                              static_cast<unsigned long long>(
                                  utils::Timer::millis() - enqueueStartMs),
                              static_cast<unsigned int>(enqueueResult));
            }
            checkpoint();
            if (enqueueResult == OutboxResult::OK) {
                _logger.debug(logging::TAG_MQTT,
                              "[TELEMETRY][OUTBOX] persisted seq=%llu topic=%s",
                              static_cast<unsigned long long>(sequence),
                              _pendingTelemetry.topic);
                _hasPendingTelemetry = false;
                _pendingTelemetry = MqttPublishMessage{};
            } else {
                _logger.error(logging::TAG_MQTT,
                              "[TELEMETRY][ERROR] outbox enqueue failed result=%u; retaining handoff",
                              static_cast<unsigned int>(enqueueResult));
            }
        }

        if (!_client.connected()) {
            checkpoint();
            vTaskDelay(pdMS_TO_TICKS(10U));
            continue;
        }

        if (_outboxReady && _client.connected() &&
            nowMs - _lastTelemetryReplayMs >= 100U) {
            forticoMqttPublishBreadcrumb =
                core::watchdog_diagnostics::MQTT_OUTBOX_REPLAY;
            _lastTelemetryReplayMs = nowMs;
            ReplayContext context{this};
            const uint64_t replayStartMs = utils::Timer::millis();
            const OutboxResult replayResult = _outbox.publishNext(
                &MqttPublishTask::publishOutboxRecord, &context);
            const uint64_t replayDurationMs =
                utils::Timer::millis() - replayStartMs;
            if (logging::ENABLE_HOT_PATH_PERF_LOGS &&
                (replayResult != OutboxResult::EMPTY ||
                 replayDurationMs >= 100U)) {
                Serial.printf("[MQTT][TRACE] outbox.publishNext duration=%llu result=%u\n",
                              static_cast<unsigned long long>(
                                  replayDurationMs),
                              static_cast<unsigned int>(replayResult));
            }
            checkpoint();
            if (replayResult != OutboxResult::OK &&
                replayResult != OutboxResult::EMPTY) {
                _logger.error(logging::TAG_MQTT,
                              "[MQTT][ERROR] durable telemetry replay failed result=%u",
                              static_cast<unsigned int>(replayResult));
            }
        }

        nowMs = utils::Timer::millis();
        if (_client.connected() &&
            nowMs - _lastLatestPublishAttemptMs >= 1000U) {
            MqttPublishMessage latest{};
            uint32_t generation = 0U;
            if (_queue.peekLatestTelemetry(latest, generation)) {
                _lastLatestPublishAttemptMs = nowMs;
                forticoMqttPublishBreadcrumb =
                    core::watchdog_diagnostics::MQTT_PUBLISH_GENERAL;
                const uint64_t latestPublishStartMs = utils::Timer::millis();
                const bool published = _client.publish(
                    latest.topic, latest.payload, latest.length);
                const uint64_t latestPublishDurationMs =
                    utils::Timer::millis() - latestPublishStartMs;
                checkpoint();
                if (published) {
                    if (!_queue.acknowledgeLatestTelemetry(
                            latest.topic, generation)) {
                        _logger.warn(logging::TAG_MQTT,
                                     "[TELEMETRY][LATEST] newer state retained topic=%s",
                                     latest.topic);
                    }
                    _logger.debug(logging::TAG_MQTT,
                                  "[TELEMETRY][LATEST] publish succeeded topic=%s duration_ms=%llu",
                                  latest.topic,
                                  static_cast<unsigned long long>(
                                      latestPublishDurationMs));
                } else {
                    _logger.error(logging::TAG_MQTT,
                                  "[TELEMETRY][LATEST] publish failed; latest value retained topic=%s",
                                  latest.topic);
                }
            }
        }

        if (!_hasPendingGeneral &&
            !_queue.receive(_pendingGeneral)) {
            drivers::MqttIncomingMessage retry{};
            forticoMqttPublishBreadcrumb =
                core::watchdog_diagnostics::MQTT_POLL_INCOMING;
            const uint64_t retryPollStartMs = utils::Timer::millis();
            const bool hasRetry = _client.pollIncoming(retry);
            const uint64_t retryPollDurationMs =
                utils::Timer::millis() - retryPollStartMs;
            if (logging::ENABLE_HOT_PATH_PERF_LOGS &&
                retryPollDurationMs >= 100U) {
                Serial.printf("[MQTT][TRACE] retry pollIncoming duration=%llu result=%s\n",
                              static_cast<unsigned long long>(
                                  retryPollDurationMs),
                              hasRetry ? "message" : "empty");
            }
            if (hasRetry) {
                _logger.info(logging::TAG_MQTT,
                             "[MQTT][RX] message topic=%s payload_len=%u",
                             retry.topic,
                             static_cast<unsigned int>(retry.payloadLength));
                _commandHandler.handle(retry);
            }
            checkpoint();
            vTaskDelay(pdMS_TO_TICKS(10U));
            continue;
        }

        _hasPendingGeneral = true;
        if (nowMs - _lastGeneralPublishAttemptMs < 1000U) {
            vTaskDelay(pdMS_TO_TICKS(10U));
            continue;
        }
        _lastGeneralPublishAttemptMs = nowMs;
        forticoMqttPublishBreadcrumb =
            core::watchdog_diagnostics::MQTT_PUBLISH_GENERAL;
        const uint64_t startMs = utils::Timer::millis();
        bool tracePublish =
            traceDue(lastPublishTraceMs, startMs);
        if (tracePublish && logging::ENABLE_HOT_PATH_PERF_LOGS) {
            Serial.println(F("[MQTT][TRACE] client.publish START"));
        }
        if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
            _logger.debug(logging::TAG_MQTT,
                          "[PERF][MQTT_TASK] publish START topic=%s",
                          _pendingGeneral.topic);
        }
        const bool published = _client.publish(
            _pendingGeneral.topic, _pendingGeneral.payload,
            _pendingGeneral.length);
        const uint64_t publishDurationMs =
            utils::Timer::millis() - startMs;
        if (tracePublish) {
            Serial.printf("[MQTT][TRACE] client.publish END duration=%llu result=%s\n",
                          static_cast<unsigned long long>(publishDurationMs),
                          published ? "true" : "false");
        }
        checkpoint();
        if (logging::ENABLE_HOT_PATH_PERF_LOGS) {
            _logger.debug(logging::TAG_MQTT,
                          "[PERF][MQTT_TASK] publish END duration=%llu result=%s",
                          static_cast<unsigned long long>(publishDurationMs),
                          published ? "true" : "false");
        }
        if (published) {
            _hasPendingGeneral = false;
            _pendingGeneral = MqttPublishMessage{};
        } else {
            _logger.error(logging::TAG_MQTT,
                          "[MQTT][ERROR] publish failed; retaining dequeued message topic=%s",
                          _pendingGeneral.topic);
        }

        drivers::MqttIncomingMessage afterPublish{};
        forticoMqttPublishBreadcrumb =
            core::watchdog_diagnostics::MQTT_POLL_INCOMING;
        if (_client.pollIncoming(afterPublish)) {
            _logger.info(logging::TAG_MQTT,
                         "[MQTT][RX] message topic=%s payload_len=%u",
                         afterPublish.topic,
                         static_cast<unsigned int>(afterPublish.payloadLength));
            _commandHandler.handle(afterPublish);
        }
        checkpoint();
        vTaskDelay(pdMS_TO_TICKS(10U));
    }
}
#endif

bool MqttPublishTask::publishOutboxRecord(void* opaque, uint64_t sequence,
                                          const char* topic,
                                          const uint8_t* payload,
                                          std::size_t length)
{
    ReplayContext& context = *static_cast<ReplayContext*>(opaque);
    return context.task != nullptr &&
           context.task->_telemetrySink.publishRecord(
               context.task->_client, sequence, topic, payload, length);
}

}  // namespace services
}  // namespace fortico

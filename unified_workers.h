/**
 * @file unified_workers.h
 * @brief Thread entry worker declarations for AquaGuard All-In-One Unified Architecture
 */

#ifndef UNIFIED_WORKERS_H
#define UNIFIED_WORKERS_H

void *valve_actuator_worker(void *arg);
void *supervisor_worker(void *arg);
void *watchdog_worker(void *arg);
void *sensor_adapter_worker(void *arg);
void *http_server_worker(void *arg);
void *fault_injector_worker(void *arg);

#endif /* UNIFIED_WORKERS_H */

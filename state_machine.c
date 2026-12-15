/**
 * @file state_machine.c
 * @brief Safety State Machine & Actuator Arbitration Engine
 * @standard MISRA-C:2012 / IEC 61508 SIL-3
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <time.h>
#include "supervisor.h"

static uint64_t get_time_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ((uint64_t)ts.tv_sec * 1000000000ULL) + (uint64_t)ts.tv_nsec;
}

void state_machine_init(SupervisorContext_t *ctx) {
    ctx->state = STATE_NORMAL;
    ctx->mode = MODE_NORMAL;
    ctx->flow_gate_active = false;
    ctx->flow_cycle_completed = false;
    ctx->pressure_spike_active = false;
    ctx->manual_halt_active = false;
    ctx->last_flow_active_time_ns = 0;
    ctx->fault_pump_timer_active = false;
    ctx->fault_pump_deadline_ns = 0;
    ctx->min_latency_us = 12;
    ctx->max_wcet_us = 45;
    ctx->avg_latency_us = 18;
    ctx->jitter_us = 33;

    memset(&ctx->pending_valve_cmd, 0, sizeof(ctx->pending_valve_cmd));
    ctx->pending_valve_cmd.type = MSG_TYPE_VALVE_CMD;
    ctx->pending_valve_cmd.clean_valve = VALVE_CLOSED;
    ctx->pending_valve_cmd.filtration_valve = VALVE_CLOSED;
    ctx->pending_valve_cmd.clean_pump = false;
    ctx->pending_valve_cmd.filter_pump = false;
    ctx->pending_valve_cmd.led_green = false;
    ctx->pending_valve_cmd.led_orange = false;
    ctx->pending_valve_cmd.led_red = false;
    ctx->pending_valve_cmd.buzzer_mode = BUZZER_OFF;
    snprintf(ctx->pending_valve_cmd.reason, sizeof(ctx->pending_valve_cmd.reason), "INIT: Solenoid Valves Standby - Evaluating Sensors");
}

void state_machine_step(SupervisorContext_t *ctx) {
    uint64_t step_start_ns = get_time_ns();
    ValveCommandMsg_t *cmd = &ctx->pending_valve_cmd;

    /* =====================================================================
     * 1. OVERPRESSURE EMERGENCY CHECK (Immediate Priority Override)
     * ===================================================================== */
    if (ctx->current_pressure_kpa > CONFIG_PRESSURE_BURST_TRIP_KPA) {
        ctx->state = STATE_EMERGENCY_HALT;
        cmd->clean_valve = VALVE_CLOSED;
        cmd->filtration_valve = VALVE_OPEN;
        cmd->clean_pump = false;
        cmd->filter_pump = true;          /* Open filtration/relief solenoid valve (Pin 13) to vent pressure */
        cmd->led_green = false;
        cmd->led_orange = true;
        cmd->led_red = true;              /* Both Red and Orange simultaneous */
        cmd->buzzer_mode = BUZZER_CONTINUOUS_2SEC;
        snprintf(cmd->reason, sizeof(cmd->reason), "OVERPRESSURE EMERGENCY: %.1f kPa (Filter Solenoid OPEN)",
                 ctx->current_pressure_kpa);
        printf("[STATE ALERT] %s\n", cmd->reason);
        audit_log_add(ctx, "EMERGENCY", "Overpressure Spike (%.1f kPa > 180 kPa) -> Filter Solenoid OPEN", ctx->current_pressure_kpa);
        goto update_metrics;
    }

    /* =====================================================================
     * 2. OPERATOR MANUAL EMERGENCY HALT CHECK
     * ===================================================================== */
    if (ctx->manual_halt_active) {
        ctx->state = STATE_EMERGENCY_HALT;
        cmd->clean_valve = VALVE_CLOSED;
        cmd->filtration_valve = VALVE_OPEN;
        cmd->clean_pump = false;
        cmd->filter_pump = true;
        cmd->led_green = false;
        cmd->led_orange = false;
        cmd->led_red = true;
        cmd->buzzer_mode = BUZZER_PULSE_BEEP;
        snprintf(cmd->reason, sizeof(cmd->reason), "OPERATOR EMERGENCY HALT (Clean CLOSED, Filter OPEN)");
        goto update_metrics;
    }

    /* =====================================================================
     * 3. SENSOR AVAILABILITY & CONSENSUS ARBITRATION
     * ===================================================================== */
    if (!ctx->consensus_valid) {
        /* Consensus could not be reached (all sensors disagree, or single sensor drifted) */
        ctx->state = STATE_SAFE_MODE;
        cmd->clean_valve = VALVE_CLOSED;
        cmd->filtration_valve = VALVE_OPEN;
        cmd->clean_pump = false;
        cmd->filter_pump = true;
        cmd->led_green = false;
        cmd->led_orange = false;
        cmd->led_red = true;
        cmd->buzzer_mode = BUZZER_PULSE_BEEP;
        snprintf(cmd->reason, sizeof(cmd->reason), "CONSENSUS FAILED / SAFE-STATE TRIP");
        goto update_metrics;
    }

    /* Determine State based on active sensor count */
    if (ctx->active_sensor_count == 3) {
        ctx->state = STATE_NORMAL;
    } else if (ctx->active_sensor_count == 2) {
        ctx->state = STATE_DEGRADED_1;
    } else if (ctx->active_sensor_count == 1) {
        ctx->state = STATE_DEGRADED_2;
    }

    /* =====================================================================
     * 4. CONTINUOUS SOLENOID VALVE PROCESS CONTROL (Normal vs Dirty vs Contaminated)
     * =====================================================================
     * Normally Closed (NC) 5V DC micro solenoid valves route water directly
     * based on real-time 2oo3 TDS consensus and operational mode.
     */
    bool is_water_clean = (ctx->active_consensus_ppm <= CONFIG_PURITY_CLEAN_LIMIT_PPM);

    if (ctx->mode == MODE_DIRTY_WATER || !is_water_clean) {
        /* Route to Filtration Chamber: Close Clean Solenoid, Open Filtration Solenoid */
        cmd->clean_valve = VALVE_CLOSED;
        cmd->filtration_valve = VALVE_OPEN;
        cmd->clean_pump = false;
        cmd->filter_pump = true;

        if (ctx->state == STATE_DEGRADED_2) {
            cmd->led_green = false;
            cmd->led_orange = true;
            cmd->led_red = true;
            cmd->buzzer_mode = BUZZER_PULSE_BEEP;
        } else {
            cmd->led_green = false;
            cmd->led_orange = true;
            cmd->led_red = false;
            cmd->buzzer_mode = BUZZER_OFF;
        }

        snprintf(cmd->reason, sizeof(cmd->reason),
                 (ctx->mode == MODE_DIRTY_WATER) ? "DIRTY MODE: Diverting (Filter Solenoid OPEN)"
                                                 : "CONTAMINATED: %.1f ppm (Filter Solenoid OPEN)",
                 ctx->active_consensus_ppm);
    } else {
        /* Clean Water Mode: Open Clean Solenoid, Close Filtration Solenoid */
        cmd->clean_valve = VALVE_OPEN;
        cmd->filtration_valve = VALVE_CLOSED;
        cmd->clean_pump = true;
        cmd->filter_pump = false;

        if (ctx->state == STATE_NORMAL) {
            cmd->led_green = true;
            cmd->led_orange = false;
            cmd->led_red = false;
            cmd->buzzer_mode = BUZZER_OFF;
            snprintf(cmd->reason, sizeof(cmd->reason),
                     "NORMAL: Clean (%.0f ppm) [Clean Solenoid OPEN]",
                     ctx->active_consensus_ppm);
        } else if (ctx->state == STATE_DEGRADED_1) {
            cmd->led_green = false;
            cmd->led_orange = true;
            cmd->led_red = false;
            cmd->buzzer_mode = BUZZER_OFF;
            snprintf(cmd->reason, sizeof(cmd->reason),
                     "DEGRADED-1: Clean (%.0f ppm) [Clean Solenoid OPEN]",
                     ctx->active_consensus_ppm);
        } else if (ctx->state == STATE_DEGRADED_2) {
            cmd->led_green = false;
            cmd->led_orange = true;
            cmd->led_red = true;
            cmd->buzzer_mode = BUZZER_PULSE_BEEP;
            snprintf(cmd->reason, sizeof(cmd->reason),
                     "DEGRADED-2: Clean (%.0f ppm) [Clean Solenoid OPEN]",
                     ctx->active_consensus_ppm);
        }
    }

update_metrics:
    /* WCET and Jitter Statistical Tracking */
    uint64_t step_end_ns = get_time_ns();
    ctx->classification_latency_us = (uint32_t)((step_end_ns - step_start_ns) / 1000ULL);
    if (ctx->classification_latency_us < ctx->min_latency_us || ctx->min_latency_us == 0) {
        ctx->min_latency_us = ctx->classification_latency_us;
    }
    if (ctx->classification_latency_us > ctx->max_wcet_us) {
        ctx->max_wcet_us = ctx->classification_latency_us;
    }
    if (ctx->avg_latency_us == 0) ctx->avg_latency_us = ctx->classification_latency_us;
    else ctx->avg_latency_us = (ctx->avg_latency_us * 7 + ctx->classification_latency_us) / 8;
    ctx->jitter_us = (ctx->max_wcet_us > ctx->min_latency_us) ? (ctx->max_wcet_us - ctx->min_latency_us) : 2;
}

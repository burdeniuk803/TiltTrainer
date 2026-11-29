#include "app.h"
#include "build_id.h"
#include "receiver.h"
#include <string.h>
TimedActor console;
extern UART_HandleTypeDef huart2;
static char ring[1152], command[48];
static unsigned head, tail, inflight, peak, length;
static volatile unsigned tx_index, tx_limit;
static uint32_t first_byte, commands, overrun, seen_losses, invalid_lines, dropped, busy_commands;
static tt_receiver receiver;
static QEvt const io_ready = QEVT_INITIALIZER(UART_DONE_SIG);
static bool discard;
static QState idle(TimedActor *const me, QEvt const *const e);
static QState sending(TimedActor *const me, QEvt const *const e);
static QState operational(TimedActor *const me, QEvt const *const e);
static unsigned used(void) { return (head + sizeof ring - tail) % sizeof ring; }
static bool append(char const *line) {
    unsigned n = strlen(line);
    if (n >= sizeof ring - used()) {
        ++dropped;
        return false;
    }
    for (unsigned i = 0; i < n; ++i) {
        ring[head] = line[i];
        head = (head + 1U) % sizeof ring;
    }
    if (used() > peak)
        peak = used();
    return true;
}
/* Called only by the Console AO during a command or status dispatch. */
void console_reply(char const *format, ...) {
    char line[160];
    va_list args;
    va_start(args, format);
    int count = tt_wire_format(line, sizeof line, format, args);
    va_end(args);
    if (count < 0 || (unsigned)count >= sizeof line) {
        ++dropped;
        return;
    }
    append(line);
}
static bool transmit(void) {
    if (head == tail)
        return false;
    /* Snapshot every queued byte, including the prefix after the wrap.
       head cannot reach tail while the ring contains outstanding data. */
    inflight = used();
    tx_index = tail;
    tx_limit = head;
    USART2->ICR = USART_ICR_TCCF;
    SET_BIT(USART2->CR1, USART_CR1_TXEIE_TXFNFIE);
    return true;
}
static bool argument(char const *prefix, unsigned max, unsigned *out) {
    size_t n = strlen(prefix);
    if (strncmp(command, prefix, n) || !command[n])
        return false;
    unsigned v = 0;
    for (char const *p = command + n; *p; ++p) {
        if (*p < '0' || *p > '9' || v > max / 10U)
            return false;
        v = v * 10U + (unsigned)(*p - '0');
        if (v > max)
            return false;
    }
    *out = v;
    return true;
}
static void command_busy(void) {
    ++busy_commands;
    console_reply("ERROR busy\r\n");
}
static void parse(void) {
    unsigned n;
    ++commands;
    console_reply("ACK n=%lu rx_us=%lu start_us=%lu resolution_us=1000 cmd=%s\r\n",
            (unsigned long)commands, (unsigned long)first_byte, (unsigned long)tt_now_us(),
            command);
    if (!strcmp(command, "TASKS") || !strcmp(command, "STACK"))
        app_task_stats();
    else if (!strcmp(command, "QSTAT"))
        app_pool_stats();
    else if (!strcmp(command, "STATS")) {
        if (!app_try_post(TRAINER, STATUS_SIG) || !app_try_post(STORE, FLASH_SIG))
            command_busy();
        console_reply("IO rx_overflow=%lu rx_overrun=%lu line_overflow=%lu tx_drop=%lu tx_peak=%u "
                "commands=%lu cmd_busy=%lu\r\n",
                (unsigned long)receiver.dropped, (unsigned long)overrun,
                (unsigned long)invalid_lines, (unsigned long)(dropped + lost_lines), peak,
                (unsigned long)commands, (unsigned long)busy_commands);
        if (!app_try_post(CONSOLE, STATS_SIG))
            command_busy();
    } else if (!strcmp(command, "CLOCK")) {
        console_reply(
            "CLOCK now_us=%lu app_ms=%lu hal_ms=%lu resolution_us=1000 masked_ticks=UNKNOWN\r\n",
            (unsigned long)tt_now_us(), (unsigned long)tt_millis(), (unsigned long)HAL_GetTick());
    } else if (!strcmp(command, "FLASH")) {
        if (!app_try_post(STORE, FLASH_SIG)) command_busy();
    } else if (!strcmp(command, "SAVE")) {
        if (!app_try_number(TRAINER, SAVE_SIG, 0)) command_busy();
    } else if (!strcmp(command, "LAST")) {
        if (!app_try_post(STORE, LAST_SIG)) command_busy();
    } else if (!strcmp(command, "CHECK")) {
        if (!app_try_post(STORE, CHECK_SIG)) command_busy();
    } else if (!strcmp(command, "DUMP")) {
        if (!app_try_post(STORE, DUMP_SIG)) command_busy();
    } else if (!strcmp(command, "FAULT") || !strcmp(command, "f")) {
        if (!app_try_post(MOTION, INJECT_SIG)) command_busy();
    } else if (!strcmp(command, "RESET") || !strcmp(command, "r"))
        NVIC_SystemReset();
    else if (argument("PERIOD ", 100, &n) && n) {
        if (!app_try_number(TRAINER, SET_PERIOD_SIG, n)) command_busy();
    } else if (argument("QUIET ", 1, &n)) {
        if (!app_try_number(TRAINER, QUIET_SIG, n)) command_busy();
    }
    else if (argument("WORK ", 50000, &n)) {
        if (app_try_number(STORE, WORK_SIG, n))
            console_reply("WORK requested_us=%u resolution_us=1000\r\n", n);
        else
            command_busy();
    } else if (!strcmp(command, "HELP"))
        console_reply("HELP STATS CLOCK FLASH SAVE LAST CHECK DUMP FAULT RESET PERIOD 1..100 WORK "
                "0..50000 QUIET 0|1 TASKS STACK QSTAT\r\n");
    else
        console_reply("ERROR unknown_command\r\n");
}
static void service_rx(void) {
    uint32_t losses = receiver.dropped + overrun;
    if (losses != seen_losses) {
        discard = true;
        length = 0;
        seen_losses = losses;
    }
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t ch;
        uint32_t stamp;
        if (!tt_take_byte(&receiver, &ch, &stamp))
            return;
        if (ch == '\r')
            continue;
        if (ch == '\n') {
            if (discard) {
                ++invalid_lines;
                discard = false;
            } else if (length) {
                command[length] = 0;
                parse();
            }
            length = 0;
            return;
        }
        if (!length)
            first_byte = stamp;
        if (length >= sizeof command - 1U || ch < 32 || ch > 126)
            discard = true;
        if (!discard)
            command[length++] = (char)ch;
    }
}
static QState initial(TimedActor *const me, QEvt const *const e) {
    (void)e;
    QTimeEvt_armX(&console.timer, 1U, 0U);
    return Q_TRAN(&idle);
}
static QState idle(TimedActor *const me, QEvt const *const e) {
    if (e->sig == LOG_SIG) {
        append(((LineEvent const *)e)->line);
        if (transmit())
            return Q_TRAN(&sending);
        return Q_HANDLED();
    }
    if (e->sig == PULSE_SIG || e->sig == UART_DONE_SIG) {
        if (e->sig == PULSE_SIG)
            (void)QTimeEvt_rearm(&console.timer, 1U);
        service_rx();
        if (transmit())
            return Q_TRAN(&sending);
        return Q_HANDLED();
    }
    return Q_SUPER(&operational);
}
static QState sending(TimedActor *const me, QEvt const *const e) {
    if (e->sig == PULSE_SIG || e->sig == UART_DONE_SIG) {
        if (e->sig == PULSE_SIG)
            (void)QTimeEvt_rearm(&console.timer, 1U);
        service_rx();
        /* Each byte has been copied into TDR before the ISR advances the index.
           TXE gates the next write even when the shift register is still busy. */
        if (tx_index != tx_limit)
            return Q_HANDLED();
        tail = (tail + inflight) % sizeof ring;
        inflight = 0;
        if (!transmit())
            return Q_TRAN(&idle);
        return Q_HANDLED();
    }
    return Q_SUPER(&operational);
}
static QState operational(TimedActor *const me, QEvt const *const e) {
    switch (e->sig) {
    case LOG_SIG:
        append(((LineEvent const *)e)->line);
        return Q_HANDLED();
    case STATS_SIG:
        console_reply("STATS_END t_us=%lu build=%s\r\n", (unsigned long)tt_now_us(), TT_BUILD_ID);
        return Q_HANDLED();
    }
    return Q_SUPER(&QHsm_top);
}
void app_rx_interrupt(void) {
    uint32_t flags = USART2->ISR;
    bool notify = false;
    if (flags & USART_ISR_ORE) {
        ++overrun;
        USART2->ICR = USART_ICR_ORECF;
    }
    if (flags & USART_ISR_RXNE_RXFNE) {
        uint8_t byte = (uint8_t)USART2->RDR;
        tt_receive_byte(&receiver, byte, tt_now_us());
        notify = byte == '\n';
    }
    if ((flags & USART_ISR_TXE_TXFNF) && (USART2->CR1 & USART_CR1_TXEIE_TXFNFIE)) {
        unsigned index = tx_index;
        USART2->TDR = (uint8_t)ring[index];
        ++index;
        tx_index = index == sizeof ring ? 0U : index;
        if (tx_index == tx_limit) {
            CLEAR_BIT(USART2->CR1, USART_CR1_TXEIE_TXFNFIE);
            notify = true;
        }
    }
    if (notify) {
        BaseType_t wake = pdFALSE;
        /* A notification is only a hint. Bytes and the completed index stay
           visible to the periodic service if the queue is near capacity. */
        QACTIVE_POST_X_FROM_ISR(actors[CONSOLE], &io_ready, 1U, &wake, NULL);
        portYIELD_FROM_ISR(wake);
    }
}
void console_ctor(void) {
    QActive_ctor(&console.super, Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&console.timer, &console.super, PULSE_SIG, 0);
}

#include "app.h"
#include <string.h>

TimedActor store;
static tt_journal journal;
static tt_session next_save;
static bool pending;
static uint32_t operation, started, destination, error, bad_words;
static unsigned word, scan_index, work_us, work_left, dump_slot;
static bool dumping, work_active;
static volatile uint32_t load_state;
static QTimeEvt service_timer;
static const unsigned journal_base = 0x08007000U;
static QState available(TimedActor *const me, QEvt const *const e);
static QState idle(TimedActor *const me, QEvt const *const e);
static QState writing(TimedActor *const me, QEvt const *const e);
static QState checking(TimedActor *const me, QEvt const *const e);

static unsigned slot_address(unsigned slot) {
    return journal_base + slot / TT_JOURNAL_SLOTS * TT_JOURNAL_PAGE +
           slot % TT_JOURNAL_SLOTS * TT_RECORD_BYTES;
}
static void read_bytes(void *unused, unsigned offset, uint8_t *dest, unsigned count) {
    (void)unused;
    memcpy(dest, (void const *)(journal_base + offset), count);
}
static void scan(void) {
    tt_storage storage = {.read = read_bytes};
    tt_journal_open(&journal, storage);
}
static void start_word(void) {
    operation = 2;
    destination = slot_address(journal.destination) + word * 8U;
    uint32_t data[2];
    memcpy(data, journal.pending + word * 8U, 8);
    SET_BIT(FLASH->CR, FLASH_CR_PG);
    volatile uint32_t *address = (volatile uint32_t *)destination;
    address[0] = data[0];
    __ISB();
    address[1] = data[1];
    started = tt_millis();
}
static void finish(bool ok) {
    HAL_FLASH_Lock();
    GPIOA->BSRR = (uint32_t)GPIO_PIN_7 << 16;
    journal.busy = false;
    journal.failed = !ok;
    if (ok) {
        journal.found = true;
        journal.latest_slot = journal.destination;
        tt_decode(journal.pending, &journal.latest);
    }
    app_log("STORE t_us=%lu result=%s seq=%lu resolution_us=1000\r\n", (unsigned long)tt_now_us(),
            ok ? "OK" : "ERROR", (unsigned long)journal.latest.sequence);
}
static bool begin(void) {
    if (!pending)
        return false;
    pending = false;
    if (!tt_journal_save(&journal, &next_save))
        return false;
    word = 0;
    error = 0;
    bad_words = 0;
    if ((FLASH->SR & (FLASH_SR_BSY1 | FLASH_SR_CFGBSY)) || HAL_FLASH_Unlock() != HAL_OK) {
        finish(false);
        return false;
    }
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR |
                FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_PGSERR;
    GPIOA->BSRR = GPIO_PIN_7;
    if (journal.erase_first) {
        operation = 1;
        unsigned page = journal.destination / TT_JOURNAL_SLOTS;
        destination = journal_base + page * TT_JOURNAL_PAGE;
        FLASH->CR = (FLASH->CR & ~FLASH_CR_PNB) | ((14U + page) << FLASH_CR_PNB_Pos) |
                    FLASH_CR_PER | FLASH_CR_STRT;
        started = tt_millis();
    } else
        start_word();
    return true;
}
static void tick_work(void) {
    /* A delayed Store reads the current flash status once. Replaying elapsed
       polls would only put duplicate STEP events ahead of SAVE and WORK. */
    (void)QTimeEvt_rearm(&service_timer, 1U);
    if (!work_active && work_us) {
        work_left = work_us;
        GPIOA->BSRR = GPIO_PIN_10;
        work_active = true;
        app_post(STORE, WORK_END_SIG);
    }
    if (dumping) {
        if (dump_slot == 2U * TT_JOURNAL_SLOTS) {
            dumping = false;
            app_log("DUMP_END\r\n");
        } else {
            tt_session s;
            unsigned slot = dump_slot++;
            if (tt_decode((void const *)slot_address(slot), &s))
                app_log("RECORD slot=%u seq=%lu time_ms=%lu peak=%u departures=%u\r\n", slot,
                        (unsigned long)s.sequence, (unsigned long)s.time_ms, s.peak_ddeg,
                        s.departures);
        }
    }
}
static QState initial(TimedActor *const me, QEvt const *const e) {
    (void)e;
    scan();
    QTimeEvt_armX(&service_timer, 1U, 0U);
    return Q_TRAN(&idle);
}
static QState idle(TimedActor *const me, QEvt const *const e) {
    if (e->sig == STEP_SIG) {
        tick_work();
        if (begin())
            return Q_TRAN(&writing);
        return Q_HANDLED();
    }
    return Q_SUPER(&available);
}
static QState writing(TimedActor *const me, QEvt const *const e) {
    if (e->sig != STEP_SIG)
        return Q_SUPER(&available);
    tick_work();
    if (FLASH->SR & (FLASH_SR_BSY1 | FLASH_SR_CFGBSY)) {
        if (tt_millis() - started < 100U)
            return Q_HANDLED();
        error = FLASH->SR;
        finish(false);
        return Q_TRAN(&idle);
    }
    error = FLASH->SR & (FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR |
                         FLASH_SR_SIZERR | FLASH_SR_PGSERR);
    CLEAR_BIT(FLASH->CR, FLASH_CR_PER | FLASH_CR_PG);
    if (error) {
        finish(false);
        return Q_TRAN(&idle);
    }
    if (operation == 1) {
        scan_index = 0;
        return Q_TRAN(&checking);
    }
    if (memcmp((void const *)destination, journal.pending + word * 8U, 8)) {
        bad_words = 1;
        finish(false);
        return Q_TRAN(&idle);
    }
    if (++word < 5U) {
        start_word();
        return Q_HANDLED();
    }
    tt_session check;
    finish(tt_decode((void const *)slot_address(journal.destination), &check));
    return Q_TRAN(&idle);
}
static QState checking(TimedActor *const me, QEvt const *const e) {
    if (e->sig != STEP_SIG)
        return Q_SUPER(&available);
    tick_work();
    volatile uint32_t const *p = (volatile uint32_t const *)destination;
    for (unsigned i = 0; i < 32U; ++i)
        if (p[scan_index++] != UINT32_MAX)
            ++bad_words;
    if (scan_index < 512U)
        return Q_HANDLED();
    if (bad_words) {
        finish(false);
        return Q_TRAN(&idle);
    }
    start_word();
    return Q_TRAN(&writing);
}
static QState available(TimedActor *const me, QEvt const *const e) {
    switch (e->sig) {
    case SAVE_SIG:
        next_save = ((SaveEvent const *)e)->session;
        pending = true;
        return Q_HANDLED();
    case WORK_END_SIG: {
        /* Bound one RTC slice to 200 us on the MCU clock. */
        unsigned slice = work_left < 200U ? work_left : 200U;
        uint32_t modulus = SysTick->LOAD + 1U, start = SysTick->VAL;
        uint32_t cycles = (SystemCoreClock / 1000000U) * slice;
        do {
            load_state = load_state * 1664525U + 1013904223U;
        } while ((start + modulus - SysTick->VAL) % modulus < cycles);
        work_left -= slice;
        if (work_left && work_us)
            app_post(STORE, WORK_END_SIG);
        else {
            GPIOA->BSRR = (uint32_t)GPIO_PIN_10 << 16;
            work_active = false;
        }
        return Q_HANDLED();
    }
    case WORK_SIG:
        work_us = ((NumberEvent const *)e)->value;
        return Q_HANDLED();
    case DUMP_SIG:
        dump_slot = 0;
        dumping = true;
        return Q_HANDLED();
    case FLASH_SIG:
        app_log("FLASH op=%lu hal=%u error=%lu address=%lu bad_words=%lu\r\n",
                (unsigned long)operation, (unsigned)journal.failed, (unsigned long)error,
                (unsigned long)destination, (unsigned long)bad_words);
        return Q_HANDLED();
    case CHECK_SIG:
        if (journal.busy)
            app_log("CHECK BUSY\r\n");
        else {
            scan();
            app_log("CHECK valid=%u damaged=%u seq=%lu\r\n", journal.valid, journal.damaged,
                    (unsigned long)journal.latest.sequence);
        }
        return Q_HANDLED();
    case LAST_SIG: {
        tt_session const *s = &journal.latest;
        app_log("LAST found=%u seq=%lu time_ms=%lu base_mg=%d,%d,%d adc=%u peak_ddeg=%u "
                "departures=%u calibrations=%u invalid=%u\r\n",
                journal.found, (unsigned long)s->sequence, (unsigned long)s->time_ms, s->base_mg[0],
                s->base_mg[1], s->base_mg[2], s->adc, s->peak_ddeg, s->departures, s->calibrations,
                s->invalid);
        return Q_HANDLED();
    }
    }
    return Q_SUPER(&QHsm_top);
}
void store_ctor(void) {
    QActive_ctor(&store.super, Q_STATE_CAST(&initial));
    QTimeEvt_ctorX(&service_timer, &store.super, STEP_SIG, 0U);
}

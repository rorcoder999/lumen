/**
 * LUMEN — B1 debounce and gesture decode.
 *
 * The decode is deliberately written as a pure-ish state machine
 * (`debounce_step`) that takes a raw pressed/released level and a timestamp.
 * That is what makes `btn test` possible: the same state machine can be driven
 * from a synthetic 1 ms clock with scripted contact bounce, so the logic is
 * verifiable from the host without anyone pressing a button 50 times.
 *
 * Gesture timing choices worth knowing:
 *   - BTN_LONG fires the instant the hold passes the threshold, not on release.
 *     Immediate feedback, and the subsequent release is then suppressed.
 *   - BTN_SHORT is necessarily deferred by LUMEN_BTN_DOUBLE_GAP_MS, because
 *     until that window closes a short press is indistinguishable from the
 *     first half of a double.
 */

#include "core/button.h"

#include "io/cli.h"
#include "io/vcp.h"
#include "lumen_config.h"
#include "stm32l4xx_hal.h"

#include <stddef.h>

_Static_assert((LUMEN_BTN_EVENT_QUEUE & (LUMEN_BTN_EVENT_QUEUE - 1U)) == 0U,
               "LUMEN_BTN_EVENT_QUEUE must be a power of two");

#define BTN_PORT GPIOC
#define BTN_PIN  GPIO_PIN_13
#define Q_MASK   ((uint8_t)(LUMEN_BTN_EVENT_QUEUE - 1U))

/* ---- decode state machine ----------------------------------------------- */

typedef struct {
    bool     level;          /**< last raw level seen (true = pressed) */
    bool     stable;         /**< debounced level */
    uint16_t agree_ms;       /**< how long raw has agreed with itself */
    uint32_t press_ms;       /**< tick at which the press was committed */
    bool     long_fired;
    bool     short_pending;
    uint32_t short_ms;
} debounce_t;

static void debounce_reset(debounce_t *st)
{
    st->level         = false;
    st->stable        = false;
    st->agree_ms      = 0U;
    st->press_ms      = 0U;
    st->long_fired    = false;
    st->short_pending = false;
    st->short_ms      = 0U;
}

/** Advance one millisecond. @return the gesture emitted this step, if any. */
static btn_event_t debounce_step(debounce_t *st, bool pressed, uint32_t now_ms)
{
    if (pressed != st->level) {
        st->level    = pressed;
        st->agree_ms = 0U;                 /* bounce: restart the window */
    } else if (st->agree_ms < LUMEN_BTN_DEBOUNCE_MS) {
        st->agree_ms++;
        if (st->agree_ms >= LUMEN_BTN_DEBOUNCE_MS && pressed != st->stable) {
            st->stable = pressed;

            if (pressed) {
                st->press_ms   = now_ms;
                st->long_fired = false;
            } else if (!st->long_fired) {
                if (st->short_pending &&
                    (now_ms - st->short_ms) < LUMEN_BTN_DOUBLE_GAP_MS) {
                    st->short_pending = false;
                    return BTN_DOUBLE;
                }
                st->short_pending = true;
                st->short_ms      = now_ms;
            }
        }
    }

    if (st->stable && !st->long_fired &&
        (now_ms - st->press_ms) >= LUMEN_BTN_LONG_MS) {
        st->long_fired    = true;
        st->short_pending = false;         /* a long press is not a short one */
        return BTN_LONG;
    }

    if (st->short_pending &&
        (now_ms - st->short_ms) >= LUMEN_BTN_DOUBLE_GAP_MS) {
        st->short_pending = false;
        return BTN_SHORT;
    }

    return BTN_NONE;
}

/* ---- live instance ------------------------------------------------------ */

static debounce_t s_live;

static volatile btn_event_t s_queue[LUMEN_BTN_EVENT_QUEUE];
static volatile uint8_t     s_q_head;
static volatile uint8_t     s_q_tail;

static volatile uint32_t s_edges;
static uint32_t          s_shorts;
static uint32_t          s_longs;
static uint32_t          s_doubles;
static volatile uint32_t s_lost;

static void queue_push(btn_event_t ev)
{
    const uint8_t next = (uint8_t)((s_q_head + 1U) & Q_MASK);
    if (next == s_q_tail) {
        s_lost++;
        return;
    }
    s_queue[s_q_head] = ev;
    s_q_head          = next;
}

void button_sample_isr(void)
{
    /* Active low: pin low means pressed. */
    const bool pressed =
        (HAL_GPIO_ReadPin(BTN_PORT, BTN_PIN) == GPIO_PIN_RESET);

    const btn_event_t ev = debounce_step(&s_live, pressed, HAL_GetTick());
    if (ev != BTN_NONE) {
        queue_push(ev);
    }
}

bool button_get_event(btn_event_t *out)
{
    if (s_q_tail == s_q_head) {
        return false;
    }
    const btn_event_t ev = s_queue[s_q_tail];
    s_q_tail = (uint8_t)((s_q_tail + 1U) & Q_MASK);

    switch (ev) {
    case BTN_SHORT:  s_shorts++;  break;
    case BTN_LONG:   s_longs++;   break;
    case BTN_DOUBLE: s_doubles++; break;
    default:                      break;
    }

    *out = ev;
    return true;
}

const char *button_event_name(btn_event_t ev)
{
    switch (ev) {
    case BTN_SHORT:  return "SHORT";
    case BTN_LONG:   return "LONG";
    case BTN_DOUBLE: return "DOUBLE";
    default:         return "NONE";
    }
}

void button_get_stats(btn_stats_t *out)
{
    out->edges   = s_edges;
    out->shorts  = s_shorts;
    out->longs   = s_longs;
    out->doubles = s_doubles;
    out->lost    = s_lost;
}

/* EXTI is a wake source (Phase 9) and an honest bounce counter. It deliberately
 * does no decoding — that belongs on the tick. */
void EXTI15_10_IRQHandler(void)
{
    if (__HAL_GPIO_EXTI_GET_IT(BTN_PIN) != 0U) {
        __HAL_GPIO_EXTI_CLEAR_IT(BTN_PIN);
        s_edges++;
    }
}

void button_init(void)
{
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_SYSCFG_CLK_ENABLE();   /* EXTICR lives in SYSCFG */

    GPIO_InitTypeDef gpio = {
        .Pin  = BTN_PIN,
        .Mode = GPIO_MODE_IT_RISING_FALLING,
        .Pull = GPIO_PULLUP,         /* B1 floats high; pressing pulls to GND */
    };
    HAL_GPIO_Init(BTN_PORT, &gpio);

    debounce_reset(&s_live);

    /* Lowest priority of our three sources — it only counts edges. */
    HAL_NVIC_SetPriority(EXTI15_10_IRQn, 7, 0);
    HAL_NVIC_EnableIRQ(EXTI15_10_IRQn);
}

/* ---- self-test ---------------------------------------------------------- */

/**
 * Drive a scripted level sequence through a private state machine at 1 ms/step
 * and collect what it emits. `script` is a list of {pressed, duration_ms}.
 */
typedef struct {
    bool     pressed;
    uint32_t ms;
} seg_t;

static uint32_t run_script(const seg_t *segs, uint8_t n_segs,
                           btn_event_t *events, uint8_t max_events)
{
    debounce_t st;
    uint32_t   now   = 0U;
    uint32_t   count = 0U;

    debounce_reset(&st);

    for (uint8_t i = 0U; i < n_segs; i++) {
        for (uint32_t t = 0U; t < segs[i].ms; t++) {
            const btn_event_t ev = debounce_step(&st, segs[i].pressed, now);
            now++;
            if (ev != BTN_NONE && count < max_events) {
                events[count++] = ev;
            }
        }
    }
    return count;
}

static bool check(const char *label, const seg_t *segs, uint8_t n_segs,
                  const btn_event_t *want, uint8_t n_want)
{
    btn_event_t got[8];
    const uint32_t n_got = run_script(segs, n_segs, got, 8U);

    bool ok = (n_got == n_want);
    for (uint8_t i = 0U; ok && i < n_want; i++) {
        ok = (got[i] == want[i]);
    }

    vcp_printf("  %-22s %s  expected", label, ok ? "PASS" : "FAIL");
    for (uint8_t i = 0U; i < n_want; i++) {
        vcp_printf(" %s", button_event_name(want[i]));
    }
    if (n_want == 0U) {
        vcp_puts(" nothing");
    }
    vcp_puts(", got");
    for (uint32_t i = 0U; i < n_got; i++) {
        vcp_printf(" %s", button_event_name(got[i]));
    }
    if (n_got == 0U) {
        vcp_puts(" nothing");
    }
    vcp_puts("\r\n");
    return ok;
}

static bool arg_is(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int cmd_btn(int argc, char **argv)
{
    btn_stats_t st;
    button_get_stats(&st);

    if (argc >= 2 && !arg_is(argv[1], "test")) {
        vcp_puts("usage: btn [test]\r\n");
        return -1;
    }

    if (argc < 2) {
        vcp_printf("edges %lu  short %lu  long %lu  double %lu  lost %lu\r\n",
                   (unsigned long)st.edges, (unsigned long)st.shorts,
                   (unsigned long)st.longs, (unsigned long)st.doubles,
                   (unsigned long)st.lost);
        vcp_printf("debounce %u ms, long %u ms, double gap %u ms\r\n",
                   (unsigned)LUMEN_BTN_DEBOUNCE_MS,
                   (unsigned)LUMEN_BTN_LONG_MS,
                   (unsigned)LUMEN_BTN_DOUBLE_GAP_MS);
        vcp_puts("'btn test' runs the debounce self-test\r\n");
        return 0;
    }

    /* Scenarios. Times are chosen relative to the config, and the bouncy ones
     * are what a real dome switch does for the first few ms. */
    static const seg_t clean[]  = { {true, 60}, {false, 400} };
    static const seg_t bouncy[] = { {true, 2}, {false, 1}, {true, 2},
                                    {false, 2}, {true, 60}, {false, 400} };
    static const seg_t glitch[] = { {false, 20}, {true, 8}, {false, 400} };
    static const seg_t held[]   = { {true, 900}, {false, 400} };
    static const seg_t dbl[]    = { {true, 50}, {false, 50},
                                    {true, 50}, {false, 400} };
    /* Two full short presses far enough apart to stay separate. */
    static const seg_t twice[]  = { {true, 60}, {false, 400},
                                    {true, 60}, {false, 400} };

    static const btn_event_t w_short[]  = { BTN_SHORT };
    static const btn_event_t w_long[]   = { BTN_LONG };
    static const btn_event_t w_double[] = { BTN_DOUBLE };
    static const btn_event_t w_two[]    = { BTN_SHORT, BTN_SHORT };

    vcp_puts("debounce self-test:\r\n");
    uint8_t fails = 0U;

    fails += check("clean short press", clean, 2U, w_short, 1U)   ? 0U : 1U;
    fails += check("bouncy short press", bouncy, 6U, w_short, 1U) ? 0U : 1U;
    fails += check("8 ms glitch", glitch, 3U, NULL, 0U)           ? 0U : 1U;
    fails += check("900 ms hold", held, 2U, w_long, 1U)           ? 0U : 1U;
    fails += check("double tap", dbl, 4U, w_double, 1U)           ? 0U : 1U;
    fails += check("two separate shorts", twice, 4U, w_two, 2U)   ? 0U : 1U;

    vcp_printf("%u failure(s)\r\n", (unsigned)fails);
    return (fails == 0U) ? 0 : -1;
}

static const cli_cmd_t s_cmds[] = {
    { "btn", "button counters; 'btn test' self-tests debounce", cmd_btn },
};

void button_register_cli(void)
{
    (void)cli_register(s_cmds, (uint8_t)(sizeof s_cmds / sizeof s_cmds[0]));
}

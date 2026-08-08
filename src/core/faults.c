/**
 * LUMEN — reset-cause capture and decode.
 *
 * Note on the L4 flag set: there is **no PORRSTF**. A power-on reset surfaces
 * as BORRSTF, because the brown-out detector is what releases the core in both
 * cases. So "BOR" in the decode means "power-on or brown-out", and a plain
 * power-up typically reports `BOR PIN` together.
 */

#include "core/faults.h"

#include "stm32l4xx_hal.h"

static reset_cause_t s_cause;

void faults_init(void)
{
    s_cause.rcc_csr = RCC->CSR;
    s_cause.pwr_sr1 = PWR->SR1;

    /* Sticky across resets — clear now or the next boot inherits these. */
    __HAL_RCC_CLEAR_RESET_FLAGS();
    PWR->SCR = PWR_SCR_CSBF  | PWR_SCR_CWUF1 | PWR_SCR_CWUF2 |
               PWR_SCR_CWUF3 | PWR_SCR_CWUF4 | PWR_SCR_CWUF5;
}

const reset_cause_t *faults_reset_cause(void)
{
    return &s_cause;
}

/** Append "tok " to buf if it fits. Cheap and avoids pulling in snprintf. */
static void append(char *buf, size_t buf_len, size_t *pos, const char *tok)
{
    if (*pos != 0U && *pos + 1U < buf_len) {
        buf[(*pos)++] = ' ';
    }
    for (size_t i = 0U; tok[i] != '\0' && *pos + 1U < buf_len; i++) {
        buf[(*pos)++] = tok[i];
    }
    buf[*pos] = '\0';
}

void faults_format_reset(char *buf, size_t buf_len)
{
    if (buf_len == 0U) {
        return;
    }

    size_t         pos = 0U;
    const uint32_t csr = s_cause.rcc_csr;
    const uint32_t sr1 = s_cause.pwr_sr1;

    buf[0] = '\0';

    if ((csr & RCC_CSR_LPWRRSTF) != 0U) { append(buf, buf_len, &pos, "LPWR"); }
    if ((csr & RCC_CSR_WWDGRSTF) != 0U) { append(buf, buf_len, &pos, "WWDG"); }
    if ((csr & RCC_CSR_IWDGRSTF) != 0U) { append(buf, buf_len, &pos, "IWDG"); }
    if ((csr & RCC_CSR_SFTRSTF)  != 0U) { append(buf, buf_len, &pos, "SW");   }
    if ((csr & RCC_CSR_BORRSTF)  != 0U) { append(buf, buf_len, &pos, "BOR");  }
    if ((csr & RCC_CSR_PINRSTF)  != 0U) { append(buf, buf_len, &pos, "PIN");  }
    if ((csr & RCC_CSR_OBLRSTF)  != 0U) { append(buf, buf_len, &pos, "OBL");  }
    if ((csr & RCC_CSR_FWRSTF)   != 0U) { append(buf, buf_len, &pos, "FW");   }

    if ((sr1 & PWR_SR1_SBF)  != 0U) { append(buf, buf_len, &pos, "STANDBY"); }
    if ((sr1 & PWR_SR1_WUF1) != 0U) { append(buf, buf_len, &pos, "WKUP1");   }
    if ((sr1 & PWR_SR1_WUF2) != 0U) { append(buf, buf_len, &pos, "WKUP2");   }
    if ((sr1 & PWR_SR1_WUF3) != 0U) { append(buf, buf_len, &pos, "WKUP3");   }
    if ((sr1 & PWR_SR1_WUF4) != 0U) { append(buf, buf_len, &pos, "WKUP4");   }
    if ((sr1 & PWR_SR1_WUF5) != 0U) { append(buf, buf_len, &pos, "WKUP5");   }

    if (pos == 0U) {
        append(buf, buf_len, &pos, "NONE");
    }
}

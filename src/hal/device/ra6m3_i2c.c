/*_____ I N C L U D E S ____________________________________________________*/
#include <string.h>
#include "hal_data.h"
#include "custom_func.h"
#include "isp_project_config.h"
#include "ra6m3_isp.h"
#include "ra6m3_board.h"
#include "isp_i2c_mailbox.h"

/*_____ D E C L A R A T I O N S ____________________________________________*/
static IspI2cMailbox g_box;
static unsigned char g_rx[ISP_FRAME_MAX + 1U];
/* FSP subtracts the prefetched byte only while total > loaded. Keep two
 * look-ahead bytes beyond the fixed111-byte wire window, so a110-byte short
 * read cannot look complete when its final prefetched byte exhausts total.
 */
static unsigned char g_tx[ISP_I2C_REPLY_BYTES + 2U];
static unsigned char g_reply[ISP_FRAME_MAX];
static volatile unsigned char g_end_flags;
static volatile unsigned char g_abandoned;
static volatile unsigned char g_fault;
static volatile unsigned char g_active;
static unsigned char g_ready;
static unsigned short g_published_at;

void ra6m3_i2c_data_callback(i2c_slave_callback_args_t *args);
void __wrap_iic_slave_eri_isr(void);
void __real_iic_slave_eri_isr(void);

/*_____ D E F I N I T I O N S ______________________________________________*/
#define RA6M3_I2C_STOP (R_IIC0_ICSR2_STOP_Msk)
#define RA6M3_I2C_NACK (R_IIC0_ICSR2_NACKF_Msk)
#define RA6M3_I2C_REPLY_IDLE_MS (2000U)

/*_____ M A C R O S ________________________________________________________*/

/*_____ F U N C T I O N S __________________________________________________*/
void __wrap_iic_slave_eri_isr(void)
{
    /* FSP clears ICSR2 before the completion callback. Capture without clearing
     * or consuming data. The linker wraps only this one selected IIC instance.
     */
    g_end_flags = R_IIC2->ICSR2;
    __real_iic_slave_eri_isr();
}

void ra6m3_i2c_data_callback(i2c_slave_callback_args_t *args)
{
    IspI2cMailbox snapshot;
    unsigned short at;

    if (args == 0)
    {
        return;
    }
    if (args->event == I2C_SLAVE_EVENT_RX_REQUEST)
    {
        g_active = 1U;
        if (IspMailboxStart(&g_box, 0U))
        {
            if (R_IIC_SLAVE_Read(&g_i2c_data_ctrl, g_rx, sizeof(g_rx)) != FSP_SUCCESS)
            {
                g_fault = 1U;
            }
        }
    }
    else if (args->event == I2C_SLAVE_EVENT_RX_COMPLETE)
    {
        g_active = 0U;
        if (args->bytes <= ISP_FRAME_MAX && (g_end_flags & RA6M3_I2C_STOP))
        {
            for (at = 0U; at < args->bytes; ++at)
            {
                (void)IspMailboxReceive(&g_box, g_rx[at]);
            }
            IspMailboxStop(&g_box);
        }
        else
        {
            IspMailboxInit(&g_box);
            g_abandoned = 1U;
        }
    }
    else if (args->event == I2C_SLAVE_EVENT_TX_REQUEST)
    {
        g_active = 1U;
        (void)IspMailboxStart(&g_box, 1U);
        snapshot = g_box;
        /* Preload a copy only. The live mailbox advances after physical STOP. */
        for (at = 0U; at < sizeof(g_tx); ++at)
        {
            g_tx[at] = IspMailboxNext(&snapshot);
        }
        if (R_IIC_SLAVE_Write(&g_i2c_data_ctrl, g_tx, sizeof(g_tx)) != FSP_SUCCESS)
        {
            g_fault = 1U;
        }
    }
    else if (args->event == I2C_SLAVE_EVENT_TX_COMPLETE)
    {
        g_active = 0U;
        if (args->bytes == ISP_I2C_REPLY_BYTES &&
            (g_end_flags & (RA6M3_I2C_STOP | RA6M3_I2C_NACK)) ==
                (RA6M3_I2C_STOP | RA6M3_I2C_NACK))
        {
            g_box.send_count = ISP_I2C_REPLY_BYTES;
            IspMailboxNack(&g_box);
            IspMailboxStop(&g_box);
        }
        else if (g_box.snapshot_ready)
        {
            IspMailboxInit(&g_box);
            g_abandoned = 1U;
        }
    }
    else if (args->event == I2C_SLAVE_EVENT_ABORTED ||
             args->event == I2C_SLAVE_EVENT_RX_MORE_REQUEST ||
             args->event == I2C_SLAVE_EVENT_TX_MORE_REQUEST)
    {
        g_active = 0U;
        IspMailboxInit(&g_box);
        g_abandoned = 1U;
    }
}

unsigned char Ra6m3BusInit(void)
{
    if (g_ready || g_i2c_data_cfg.channel != 2U ||
        g_i2c_data_cfg.slave != ISP_I2C_ADDRESS ||
        g_i2c_data_cfg.addr_mode != I2C_SLAVE_ADDR_MODE_7BIT ||
        g_i2c_data_cfg.p_callback != ra6m3_i2c_data_callback)
    {
        return 0U;
    }
    IspMailboxInit(&g_box);
    if (R_IIC_SLAVE_Open(&g_i2c_data_ctrl, &g_i2c_data_cfg) != FSP_SUCCESS)
    {
        return 0U;
    }
    g_ready = 1U;
    return 1U;
}

void Ra6m3BusStop(void)
{
    if (g_ready)
    {
        (void)R_IIC_SLAVE_Close(&g_i2c_data_ctrl);
        g_ready = 0U;
    }
}

unsigned char Ra6m3BusGet(unsigned char *byte)
{
    unsigned long irq;
    unsigned char result;

    irq = Ra6m3BoardIrqSave();
    result = IspMailboxGet(&g_box, byte);
    Ra6m3BoardIrqRestore(irq);
    return result;
}

unsigned char Ra6m3BusSend(const unsigned char *bytes, unsigned short size)
{
    unsigned long irq;
    unsigned char result;

    if (!g_ready || g_fault || size < 14U || size > sizeof(g_reply))
    {
        return 0U;
    }
    irq = Ra6m3BoardIrqSave();
    if (g_box.reply_ready)
    {
        Ra6m3BoardIrqRestore(irq);
        return 0U;
    }
    memcpy(g_reply, bytes, size);
    result = IspMailboxPublish(&g_box, g_reply, (unsigned char)size);
    g_published_at = (unsigned short)get_tick();
    g_abandoned = 0U;
    Ra6m3BoardIrqRestore(irq);
    return result;
}

unsigned char Ra6m3BusReplyComplete(void)
{
    return (unsigned char)(g_ready && !g_fault && g_box.reply_done);
}

unsigned char Ra6m3BusReplyAbandoned(void)
{
    return (unsigned char)(g_abandoned || g_fault);
}

#if !defined(ISP_DEVICE_BOOT)
unsigned char Ra6m3BusIdle(void)
{
    unsigned long irq;
    unsigned char idle;

    irq = Ra6m3BoardIrqSave();
    /* sending selects the last mailbox snapshot; g_active owns bus activity. */
    idle = (unsigned char)(g_ready && !g_fault && !g_active && !g_box.busy &&
                           !g_box.ready && !g_box.writing && !g_box.reply_ready);
    Ra6m3BoardIrqRestore(irq);
    return idle;
}
#endif

void Ra6m3BusPoll(void)
{
    unsigned long irq;

    irq = Ra6m3BoardIrqSave();
    IspMailboxRelease(&g_box);
    if (g_box.reply_ready && !g_active &&
        (unsigned short)((unsigned short)get_tick() - g_published_at) >= RA6M3_I2C_REPLY_IDLE_MS)
    {
        IspMailboxInit(&g_box);
        g_abandoned = 1U;
    }
    Ra6m3BoardIrqRestore(irq);
}

void Ra6m3BusDiagnostics(unsigned char *bytes)
{
    memset(bytes, 0, ISP_DIAGNOSTIC_BYTES);
}

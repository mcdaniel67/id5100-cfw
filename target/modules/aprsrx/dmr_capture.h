/* Bench discriminator recorder. Reuse the unused frame store only during
 * DMR reception. No DMA changes, no link handoff and no TX operation.
 * The host reads one immutable clip, never the moving sampler ring. */
#if !defined(INTEGRATED_BUILD) || defined(APRSRX_CAPTURE)
#error DMR_CAPTURE needs the integrated receiver and exclusive capture fields
#endif
enum { DMR_IDLE=4, DMR_RECORDING, DMR_READY, DMR_SAMPLES=2560, DMR_REQUEST=0xd1 };
typedef char dmr_fits[DMR_SAMPLES <= sizeof D.slot ? 1 : -1];

static void dmr_reset(void)
{
    volatile struct rxblk *b = BLK;
    if (!b->cap_addr) return;
    b->cap_state = CAP_UNBUILT;
    b->cap_addr = b->cap_pos = b->cap_thr = 0;
    slots_wipe();
    b->frames_addr = (uint32_t)(uintptr_t)D.slot;
}

static void dmr_step(void)
{
    volatile struct rxblk *b = BLK;
    if (!aprs_dmr(aprs_channel) || sampling_band || sampling_fast || b->gate_mode) {
        dmr_reset();
        return;
    }
    if (!b->cap_addr) {
        b->frames_addr = 0;
        b->cap_addr = (uint32_t)(uintptr_t)D.slot;
        b->cap_pos = b->cap_thr = 0;
        b->cap_state = DMR_IDLE;
    }
    if (b->cap_thr == DMR_REQUEST && b->lvl_mean) {
        b->cap_thr = 0;
        if (b->cap_state == DMR_IDLE || b->cap_state == DMR_READY) {
            b->cap_state = DMR_RECORDING;
            b->cap_pos = 0;
            b->cap_trig_env = b->lvl_mean; /* constant DC reference across clip */
        }
    }
}

static void dmr_sample(uint16_t s)
{
    volatile struct rxblk *b = BLK;
    if (b->cap_state != DMR_RECORDING || b->cap_pos >= DMR_SAMPLES) return;
    int value = (int)s - b->cap_trig_env + 128;
    ((volatile uint8_t *)D.slot)[b->cap_pos] = value < 0 ? 0 : value > 255 ? 255 : (uint8_t)value;
    if (++b->cap_pos == DMR_SAMPLES) {
        b->cap_count++;
        b->cap_state = DMR_READY;
    }
}

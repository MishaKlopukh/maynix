#include "eth.h"
#include "../include/maynix/hw.h"
#include "../kernel/vmm.h"
#include "../kernel/res.h"

static int g_eth_present;

static void eth_map(int *pt, int *po) {
    *pt = g_win_tile[SCRATCH_WIN];
    *po = g_win_off[SCRATCH_WIN];
    vmm_map_win(SCRATCH_WIN, res_tile(MAYN_RES_NET, 0), 0);
}

static void eth_unmap(int pt, int po) {
    vmm_map_win(SCRATCH_WIN, pt, po);
}

int eth_init(void) {
    g_eth_present = g_hw.has_eth ? 1 : 0;
    if (!g_eth_present) return -1;
    int pt, po;
    eth_map(&pt, &po);
    int hi = peek(SCRATCH_BASE + ETH_REG_MAC_HI) & 0xFFFF;
    int lo = peek(SCRATCH_BASE + ETH_REG_MAC_LO) & 0xFFFFFFFF;
    if (hi == 0 && lo == 0) {
        poke(SCRATCH_BASE + ETH_REG_MAC_HI, 0x024D);
        poke(SCRATCH_BASE + ETH_REG_MAC_LO, 0x41594E01);
    }
    poke(SCRATCH_BASE + ETH_REG_CTRL, ETH_CTRL_ENABLE);
    poke(SCRATCH_BASE + ETH_REG_CMD, ETH_CMD_RX_FLUSH);
    eth_unmap(pt, po);
    return 0;
}

int eth_present(void) {
    return g_eth_present;
}

int eth_status(void) {
    if (!g_eth_present) return 0;
    int pt, po;
    eth_map(&pt, &po);
    int st = peek(SCRATCH_BASE + ETH_REG_STATUS) & 0xFFFF;
    eth_unmap(pt, po);
    return st;
}

void eth_get_mac(int *mac_hi, int *mac_lo) {
    if (!g_eth_present) {
        if (mac_hi) *mac_hi = 0x024D;
        if (mac_lo) *mac_lo = 0x41594E01;
        return;
    }
    int pt, po;
    eth_map(&pt, &po);
    if (mac_hi) *mac_hi = peek(SCRATCH_BASE + ETH_REG_MAC_HI) & 0xFFFF;
    if (mac_lo) *mac_lo = peek(SCRATCH_BASE + ETH_REG_MAC_LO) & 0xFFFFFFFF;
    eth_unmap(pt, po);
}

void eth_set_loopback(int on) {
    if (!g_eth_present) return;
    int pt, po;
    eth_map(&pt, &po);
    int ctrl = peek(SCRATCH_BASE + ETH_REG_CTRL) & 0xF;
    if (on) ctrl |= ETH_CTRL_LOOPBACK;
    else    ctrl &= ~ETH_CTRL_LOOPBACK;
    ctrl |= ETH_CTRL_ENABLE;
    poke(SCRATCH_BASE + ETH_REG_CTRL, ctrl);
    eth_unmap(pt, po);
}

int eth_get_loopback(void) {
    if (!g_eth_present) return 0;
    int pt, po;
    eth_map(&pt, &po);
    int ctrl = peek(SCRATCH_BASE + ETH_REG_CTRL) & 0xF;
    eth_unmap(pt, po);
    return (ctrl & ETH_CTRL_LOOPBACK) ? 1 : 0;
}

int eth_send_words(const int *words, int nbytes) {
    if (!g_eth_present) return -1;
    if (nbytes < 14 || nbytes > ETH_MAX_FRAME) return -1;
    int nw = (nbytes + 3) >> 2;
    int pt, po;
    eth_map(&pt, &po);
    int guard = 0;
    while (((peek(SCRATCH_BASE + ETH_REG_STATUS) & ETH_STAT_TX_READY) == 0) && guard < 10000) {
        guard++;
    }
    int i;
    for (i = 0; i < nw; i++) {
        poke(SCRATCH_BASE + ETH_TX_BUF_BASE + i, words[i] & 0xFFFFFFFF);
    }
    poke(SCRATCH_BASE + ETH_REG_TX_LEN, nbytes);
    poke(SCRATCH_BASE + ETH_REG_CMD, ETH_CMD_TX_SEND);
    eth_unmap(pt, po);
    return nbytes;
}

int eth_recv_words(int *words, int max_bytes) {
    if (!g_eth_present) return 0;
    int pt, po;
    eth_map(&pt, &po);
    int st = peek(SCRATCH_BASE + ETH_REG_STATUS);
    if ((st & ETH_STAT_RX_READY) == 0) {
        eth_unmap(pt, po);
        return 0;
    }
    int rxlen = peek(SCRATCH_BASE + ETH_REG_RX_LEN) & 0xFFFF;
    if (rxlen <= 0 || rxlen > ETH_MAX_FRAME) {
        poke(SCRATCH_BASE + ETH_REG_CMD, ETH_CMD_RX_POP);
        eth_unmap(pt, po);
        return 0;
    }
    int copy_len = rxlen;
    if (copy_len > max_bytes) copy_len = max_bytes;
    int nw = (copy_len + 3) >> 2;
    int i;
    for (i = 0; i < nw; i++) {
        words[i] = peek(SCRATCH_BASE + ETH_RX_BUF_BASE + i) & 0xFFFFFFFF;
    }
    poke(SCRATCH_BASE + ETH_REG_CMD, ETH_CMD_RX_POP);
    eth_unmap(pt, po);
    return copy_len;
}

void eth_poll_wait(void) {
    if (!g_eth_present) return;
    int pt, po;
    eth_map(&pt, &po);
    poke(SCRATCH_BASE + ETH_REG_CMD, ETH_CMD_POLL_WAIT);
    eth_unmap(pt, po);
}

void eth_stats(int *tx_cnt, int *rx_cnt, int *drop_cnt) {
    if (!g_eth_present) {
        if (tx_cnt) *tx_cnt = 0;
        if (rx_cnt) *rx_cnt = 0;
        if (drop_cnt) *drop_cnt = 0;
        return;
    }
    int pt, po;
    eth_map(&pt, &po);
    if (tx_cnt) *tx_cnt = peek(SCRATCH_BASE + ETH_REG_TX_CNT) & 0xFFFFFFFF;
    if (rx_cnt) *rx_cnt = peek(SCRATCH_BASE + ETH_REG_RX_CNT) & 0xFFFFFFFF;
    if (drop_cnt) *drop_cnt = peek(SCRATCH_BASE + ETH_REG_DROP_CNT) & 0xFFFFFFFF;
    eth_unmap(pt, po);
}

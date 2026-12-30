#ifndef MAYNIX_DRV_ETH_H
#define MAYNIX_DRV_ETH_H

#define ETH_REG_STATUS    0x00
#define ETH_REG_CTRL      0x01
#define ETH_REG_CMD       0x02
#define ETH_REG_TX_LEN    0x03
#define ETH_REG_RX_LEN    0x04
#define ETH_REG_MAC_LO    0x05
#define ETH_REG_MAC_HI    0x06
#define ETH_REG_TX_CNT    0x07
#define ETH_REG_RX_CNT    0x08
#define ETH_REG_DROP_CNT  0x09

#define ETH_TX_BUF_BASE   0x100
#define ETH_RX_BUF_BASE   0x300
#define ETH_MAX_FRAME     1536
#define ETH_BUF_WORDS     384

#define ETH_STAT_LINK_UP  1
#define ETH_STAT_RX_READY 2
#define ETH_STAT_TX_READY 4
#define ETH_STAT_LOOPBACK 8

#define ETH_CTRL_ENABLE   1
#define ETH_CTRL_PROMISC  2
#define ETH_CTRL_LOOPBACK 4
#define ETH_CTRL_IRQ_EN   8

#define ETH_CMD_TX_SEND   1
#define ETH_CMD_RX_POP    2
#define ETH_CMD_RX_FLUSH  3
#define ETH_CMD_POLL_WAIT 4

int  eth_init(void);
int  eth_present(void);
int  eth_status(void);
void eth_get_mac(int *mac_hi, int *mac_lo);
void eth_set_loopback(int on);
int  eth_get_loopback(void);
int  eth_send_words(const int *words, int nbytes);
int  eth_recv_words(int *words, int max_bytes);
void eth_poll_wait(void);
void eth_stats(int *tx_cnt, int *rx_cnt, int *drop_cnt);

#endif

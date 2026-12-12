#ifndef PARKRT_GALILEO_ETH_H
#define PARKRT_GALILEO_ETH_H

#include <stdint.h>

/*
 * Driver bare-metal Ethernet UDP (Intel Quark X1000 GMAC, PCI 8086:0937)
 * para Intel Galileo Gen 2.
 *
 * - Galileo -> PC: UDP broadcast 255.255.255.255 porta 5005 (JSON, eventos e CSV)
 * - PC -> Galileo: UDP broadcast 255.255.255.255 porta 5006 (comandos 1 caractere)
 * - Funciona tanto via cabo Ethernet direto Galileo <-> PC quanto via roteador,
 *   sem precisar de DHCP, ARP ou cabo FTDI USB-Serial.
 */

#define PARKRT_UDP_TX_PORT   5005U
#define PARKRT_UDP_RX_PORT   5006U

/* Inicializa o controlador Ethernet PCI 00:14.6.
 * Nunca trava o boot caso o cabo esteja desconectado (ex.: experimento E4 em campo).
 * Retorna 1 se o controlador foi encontrado e configurado, 0 caso contrario. */
uint8_t parkrt_eth_init(void);

/* Retorna 1 se o controlador foi inicializado (hardware pronto). */
uint8_t parkrt_eth_ready(void);

/* Retorna 1 se o link fisico Ethernet (PHY) esta ativo no momento. */
uint8_t parkrt_eth_link_up(void);

/* Envia um datagrama UDP broadcast (porta 5005) com o payload informado. */
void    parkrt_eth_send_udp(const uint8_t *payload, uint16_t len);

/* Envia uma string terminada em '\0' via UDP broadcast (porta 5005). */
void    parkrt_eth_send_str(const char *str);

/* Verifica (sem bloquear) se chegou um comando UDP na porta 5006.
 * Retorna o primeiro byte do comando (ex.: 'e', 'r', 'm', '+', '-') ou 0 se nenhum. */
uint8_t parkrt_eth_poll_cmd(void);

#endif /* PARKRT_GALILEO_ETH_H */

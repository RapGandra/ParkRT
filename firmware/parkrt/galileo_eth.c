/*
 * Driver bare-metal Ethernet UDP para Intel Galileo Gen 2 (Quark X1000 GMAC)
 * Baseado nos registradores Synopsys DWMAC / Quark X1000 (PCI VID=0x8086, DID=0x0937)
 * em modo polling (sem IRQ PCI) para operacao deterministica e identica
 * no FreeRTOS e no Laco Sequencial (Superloop).
 */

#include "galileo_eth.h"
#include "galileo_pins.h"
#include "galileo_gen_defs.h"
#include <stddef.h>
#include <string.h>

/* Identificadores PCI do Quark X1000 Ethernet MAC */
#define QUARK_ETH_PCI_VID       0x8086U
#define QUARK_ETH_PCI_DID       0x0937U
#define QUARK_ETH0_BUS          0U
#define QUARK_ETH0_DEV          20U   /* 0x14 */
#define QUARK_ETH0_FN           6U    /* MAC0 conectado ao RJ45 na Galileo Gen 2 */

#define PCI_CFG_ADDR_PORT       0xCF8
#define PCI_CFG_DATA_PORT       0xCFC

/* Mapa de registradores CSR (BAR0) do Synopsys GMAC no Quark X1000 */
typedef struct {
    volatile uint32_t maccr;      /* 0x0000 MAC Configuration */
    volatile uint32_t macff;      /* 0x0004 MAC Frame Filter */
    volatile uint32_t hthr;       /* 0x0008 Hash Table High */
    volatile uint32_t htlr;       /* 0x000C Hash Table Low */
    volatile uint32_t gmiiar;     /* 0x0010 GMII Address */
    volatile uint32_t gmiidr;     /* 0x0014 GMII Data */
    volatile uint32_t fcr;        /* 0x0018 Flow Control */
    volatile uint32_t vlantag;    /* 0x001C VLAN Tag */
    volatile uint32_t version;    /* 0x0020 Version */
    volatile uint32_t debug;      /* 0x0024 Debug */
    volatile uint32_t res1[4];    /* 0x0028..0x0034 */
    volatile uint32_t ir;         /* 0x0038 Interrupt Status */
    volatile uint32_t imr;        /* 0x003C Interrupt Mask */
    volatile uint32_t macaddr0h;  /* 0x0040 MAC Address 0 High */
    volatile uint32_t macaddr0l;  /* 0x0044 MAC Address 0 Low */
    volatile uint32_t res2[46];   /* 0x0048..0x00FC */
    volatile uint32_t mmccr;      /* 0x0100 MMC Control */
    volatile uint32_t mmcrvcir;   /* 0x0104 MMC RX Interrupt */
    volatile uint32_t mmctxir;    /* 0x0108 MMC TX Interrupt */
    volatile uint32_t res3[957];  /* 0x010C..0x0FFC */
    volatile uint32_t bmr;        /* 0x1000 DMA Bus Mode */
    volatile uint32_t tpdr;       /* 0x1004 DMA Transmit Poll Demand */
    volatile uint32_t rpdr;       /* 0x1008 DMA Receive Poll Demand */
    volatile uint32_t rdla;       /* 0x100C DMA RX Descriptor List Addr */
    volatile uint32_t tdla;       /* 0x1010 DMA TX Descriptor List Addr */
    volatile uint32_t sr;         /* 0x1014 DMA Status */
    volatile uint32_t omr;        /* 0x1018 DMA Operation Mode */
    volatile uint32_t ier;        /* 0x101C DMA Interrupt Enable */
} QuarkEthCsr;

/* Bits dos registradores */
#define MACCR_RMIISPD100        0x00004000UL
#define MACCR_DM                0x00000800UL
#define MACCR_TE                0x00000008UL
#define MACCR_RE                0x00000004UL

#define MMC_CNTFREEZ            0x00000008UL
#define MMC_CNTRST              0x00000001UL

#define GMIIAR_CR               0x00000004UL  /* 100-150 MHz */
#define GMIIAR_GW               0x00000002UL
#define GMIIAR_GB               0x00000001UL

#define BMR_SWR                 0x00000001UL
#define BMR_PBL_MASK            0x00003F00UL
#define BMR_PBL16               0x00001000UL
#define BMR_FB                  0x00010000UL
#define BMR_MB                  0x04000000UL
#define BMR_RIX                 0x80000000UL

#define OMR_TSF                 0x00200000UL
#define OMR_ST                  0x00002000UL
#define OMR_OSF                 0x00000004UL
#define OMR_SR                  0x00000002UL

/* Descritores Enhanced de 16 bytes do Quark X1000 */
typedef struct {
    volatile uint32_t ctrlstat;
    volatile uint16_t buf1size;
    volatile uint16_t buf2size;
    volatile uint32_t buffer1;
    volatile uint32_t buffer2;
} EthTxDesc;

typedef struct {
    volatile uint32_t status;
    volatile uint16_t buf1size;
    volatile uint16_t buf2size;
    volatile uint32_t buffer1;
    volatile uint32_t buffer2;
} EthRxDesc;

#define TDCS_OWN                0x80000000UL
#define TDCS_LS                 0x20000000UL
#define TDCS_FS                 0x10000000UL
#define TDCS_TER                0x00200000UL

#define RDST_OWN                0x80000000UL
#define RDST_ES                 0x00008000UL
#define RDST_FS                 0x00000200UL
#define RDST_LS                 0x00000100UL
#define RDCTL1_RER              0x8000U

/* Aneis estaticos alinhados em 16 bytes (zero alocacao dinamica) */
#define ETH_TX_RING_SIZE        8U
#define ETH_TX_BUF_SIZE         512U
#define ETH_RX_RING_SIZE        16U
#define ETH_RX_BUF_SIZE         1536U

static EthTxDesc s_tx_ring[ETH_TX_RING_SIZE] __attribute__((aligned(16)));
static EthRxDesc s_rx_ring[ETH_RX_RING_SIZE] __attribute__((aligned(16)));
static uint8_t   s_tx_bufs[ETH_TX_RING_SIZE][ETH_TX_BUF_SIZE] __attribute__((aligned(16)));
static uint8_t   s_rx_bufs[ETH_RX_RING_SIZE][ETH_RX_BUF_SIZE] __attribute__((aligned(16)));

static volatile QuarkEthCsr *s_csr = NULL;
static uint8_t  s_ready     = 0;
static uint8_t  s_link_up   = 0;
static uint8_t  s_phy_addr  = 1U;
static uint32_t s_tx_tail   = 0;
static uint32_t s_rx_head   = 0;
static uint16_t s_ip_id     = 1;
static uint32_t s_last_link_check_ms = 0;

/* MAC localmente administrado ("PARK01") e IP link-local APIPA (169.254.72.10) */
static const uint8_t s_local_mac[6] = { 0x02, 0x50, 0x41, 0x52, 0x4B, 0x01 };
static const uint8_t s_local_ip[4]  = { 169, 254, 72, 10 };

/* -------------------------------------------------------------------------
 * Auxiliares PCI (Config Mechanism #1: 0xCF8 / 0xCFC)
 * ------------------------------------------------------------------------- */
static uint32_t pci_addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    return 0x80000000UL
         | ((uint32_t)bus << 16)
         | ((uint32_t)(dev & 0x1FU) << 11)
         | ((uint32_t)(fn  & 0x07U) << 8)
         | ((uint32_t)(reg & 0xFCU));
}

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg)
{
    outl(PCI_CFG_ADDR_PORT, (int32_t)pci_addr(bus, dev, fn, reg));
    return (uint32_t)inl(PCI_CFG_DATA_PORT);
}

static void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t val)
{
    outl(PCI_CFG_ADDR_PORT, (int32_t)pci_addr(bus, dev, fn, reg));
    outl(PCI_CFG_DATA_PORT, (int32_t)val);
}

static uint8_t find_quark_eth_pci(uint8_t *outBus, uint8_t *outDev, uint8_t *outFn)
{
    uint32_t id = pci_read32(QUARK_ETH0_BUS, QUARK_ETH0_DEV, QUARK_ETH0_FN, 0x00);
    if ((id & 0xFFFFU) == QUARK_ETH_PCI_VID && ((id >> 16) & 0xFFFFU) == QUARK_ETH_PCI_DID) {
        *outBus = QUARK_ETH0_BUS;
        *outDev = QUARK_ETH0_DEV;
        *outFn  = QUARK_ETH0_FN;
        return 1;
    }

    uint8_t d, f;
    for (d = 0; d < 32U; d++) {
        for (f = 0; f < 8U; f++) {
            id = pci_read32(0, d, f, 0x00);
            if ((id & 0xFFFFU) == QUARK_ETH_PCI_VID && ((id >> 16) & 0xFFFFU) == QUARK_ETH_PCI_DID) {
                *outBus = 0;
                *outDev = d;
                *outFn  = f;
                return 1;
            }
        }
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Auxiliares MDIO / PHY (com timeout curto para nunca travar)
 * ------------------------------------------------------------------------- */
static uint8_t gmii_wait_ready(uint32_t timeoutUs)
{
    uint32_t t0 = parkrt_micros();
    while (s_csr->gmiiar & GMIIAR_GB) {
        if ((parkrt_micros() - t0) > timeoutUs) return 0;
    }
    return 1;
}

static uint16_t phy_read(uint8_t phyAddr, uint8_t reg)
{
    if (!gmii_wait_ready(5000UL)) return 0xFFFFU;
    s_csr->gmiiar = ((uint32_t)(phyAddr & 0x1FU) << 11)
                  | ((uint32_t)(reg     & 0x1FU) << 6)
                  | GMIIAR_CR
                  | GMIIAR_GB;
    if (!gmii_wait_ready(5000UL)) return 0xFFFFU;
    return (uint16_t)(s_csr->gmiidr & 0xFFFFU);
}

static void phy_write(uint8_t phyAddr, uint8_t reg, uint16_t val)
{
    if (!gmii_wait_ready(5000UL)) return;
    s_csr->gmiidr = (uint32_t)val;
    s_csr->gmiiar = ((uint32_t)(phyAddr & 0x1FU) << 11)
                  | ((uint32_t)(reg     & 0x1FU) << 6)
                  | GMIIAR_CR
                  | GMIIAR_GW
                  | GMIIAR_GB;
    (void)gmii_wait_ready(5000UL);
}

static void sync_mac_speed_from_phy(void)
{
    /* Le BMSR duas vezes (bit 2 Link Status e latched-low no padrao IEEE 802.3) */
    (void)phy_read(s_phy_addr, 1);
    uint16_t bmsr = phy_read(s_phy_addr, 1);
    if (bmsr == 0xFFFFU || (bmsr & 0x0004U) == 0) {
        s_link_up = 0;
        return;
    }

    s_link_up = 1;
    uint16_t anar   = phy_read(s_phy_addr, 4);
    uint16_t anlpar = phy_read(s_phy_addr, 5);
    uint16_t common = (uint16_t)(anar & anlpar);

    uint32_t oldMaccr = s_csr->maccr;
    uint32_t maccr = oldMaccr & ~(MACCR_RMIISPD100 | MACCR_DM);

    if (common & 0x0100U) {
        /* 100BASE-TX Full Duplex */
        maccr |= (MACCR_RMIISPD100 | MACCR_DM);
    } else if (common & 0x0080U) {
        /* 100BASE-TX Half Duplex */
        maccr |= MACCR_RMIISPD100;
    } else if (common & 0x0040U) {
        /* 10BASE-T Full Duplex */
        maccr |= MACCR_DM;
    } else if (common & 0x0020U) {
        /* 10BASE-T Half Duplex (bits 0) */
    } else {
        /* Fallback padrao: 100 Mbps Full Duplex */
        maccr |= (MACCR_RMIISPD100 | MACCR_DM);
    }
    if (maccr != oldMaccr) {
        s_csr->maccr = maccr;
    }
}

/* -------------------------------------------------------------------------
 * Auxiliares de rede (Big-Endian + Checksum IPv4)
 * ------------------------------------------------------------------------- */
static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFU);
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint16_t ipv4_checksum(const uint8_t *hdr, uint16_t len)
{
    uint32_t sum = 0;
    uint16_t i;
    for (i = 0; i + 1U < len; i += 2U) {
        sum += (uint32_t)get_be16(hdr + i);
    }
    while (sum >> 16) {
        sum = (sum & 0xFFFFUL) + (sum >> 16);
    }
    return (uint16_t)(~sum & 0xFFFFUL);
}

static uint32_t irq_save_disable(void)
{
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) :: "memory");
    return flags;
}

static void irq_restore(uint32_t flags)
{
    __asm__ volatile ("pushl %0; popfl" :: "r"(flags) : "memory", "cc");
}

/* -------------------------------------------------------------------------
 * API publica
 * ------------------------------------------------------------------------- */
uint8_t parkrt_eth_init(void)
{
    uint8_t bus = 0, dev = 0, fn = 0;
    if (!find_quark_eth_pci(&bus, &dev, &fn)) {
        s_ready = 0;
        return 0;
    }

    /* Habilita Memory Space (bit 1) e Bus Master (bit 2) no PCI Command */
    uint32_t cmd = pci_read32(bus, dev, fn, 0x04);
    pci_write32(bus, dev, fn, 0x04, (cmd & 0xFFFF0000UL) | ((cmd & 0xFFFFUL) | 0x0006UL));

    /* Le BAR0 (endereco MMIO dos CSRs) */
    uint32_t bar0 = pci_read32(bus, dev, fn, 0x10) & ~0x0FUL;
    if (bar0 == 0 || bar0 == 0xFFFFFFF0UL) {
        s_ready = 0;
        return 0;
    }
    s_csr = (volatile QuarkEthCsr *)(uintptr_t)bar0;

    /* Descobre endereco do PHY (padrao 1 na Galileo Gen 2; fallback 0..3) */
    s_phy_addr = 1U;
    uint16_t phyId1 = phy_read(1U, 2);
    if (phyId1 == 0xFFFFU || phyId1 == 0x0000U) {
        uint8_t p;
        for (p = 0; p < 8U; p++) {
            uint16_t id = phy_read(p, 2);
            if (id != 0xFFFFU && id != 0x0000U) {
                s_phy_addr = p;
                break;
            }
        }
    }

    /* Se o PHY estiver em power-down ou sem auto-neg, garante auto-neg ativa */
    uint16_t bmcr = phy_read(s_phy_addr, 0);
    if (bmcr != 0xFFFFU) {
        if ((bmcr & 0x0C00U) != 0 || (bmcr & 0x1000U) == 0) {
            phy_write(s_phy_addr, 0, (uint16_t)((bmcr & ~0x0C00U) | 0x1200U));
        }
    }

    /* Aguarda brevemente o link subir (ate 1,2 s). Se sem cabo, continua mesmo assim! */
    uint32_t t0 = parkrt_millis();
    s_link_up = 0;
    while ((parkrt_millis() - t0) < 1200UL) {
        (void)phy_read(s_phy_addr, 1);
        uint16_t bmsr = phy_read(s_phy_addr, 1);
        if (bmsr != 0xFFFFU && (bmsr & 0x0004U) != 0) {
            s_link_up = 1;
            break;
        }
        parkrt_delay_ms(40);
    }

    /* Software Reset do MAC DMA (com timeout curto de 200 ms) */
    s_csr->bmr |= BMR_SWR;
    t0 = parkrt_millis();
    while (s_csr->bmr & BMR_SWR) {
        if ((parkrt_millis() - t0) > 200UL) {
            s_ready = 0;
            return 0;
        }
    }

    /* Configura DMA Bus Mode (identico ao driver Xinu validado na Galileo Gen 2) */
    uint32_t bmr = s_csr->bmr;
    bmr &= ~(BMR_PBL_MASK | BMR_MB);
    bmr |= BMR_PBL16 | BMR_FB | BMR_RIX;
    s_csr->bmr = bmr;

    /* Store-and-forward + Operate on second frame */
    s_csr->omr |= (OMR_TSF | OMR_OSF);

    /* Desabilita interrupcoes DMA (operacao 100% deterministica em polling) */
    s_csr->ier = 0;
    s_csr->imr = 0xFFFFFFFFUL;

    /* Velocidade padrao 100 Mbps Full Duplex (atualizada pelo PHY se link ativo) */
    s_csr->maccr |= (MACCR_RMIISPD100 | MACCR_DM);
    if (s_link_up) {
        sync_mac_speed_from_phy();
    }

    /* Aceita unicast proprio + broadcast FF:FF:FF:FF:FF:FF */
    s_csr->macff = 0;

    /* Reseta contadores MMC */
    s_csr->mmccr |= (MMC_CNTFREEZ | MMC_CNTRST);

    /* Programa o endereco MAC local */
    s_csr->macaddr0l = ((uint32_t)s_local_mac[0])
                     | ((uint32_t)s_local_mac[1] << 8)
                     | ((uint32_t)s_local_mac[2] << 16)
                     | ((uint32_t)s_local_mac[3] << 24);
    s_csr->macaddr0h = ((uint32_t)s_local_mac[4])
                     | ((uint32_t)s_local_mac[5] << 8)
                     | 0x80000000UL;

    /* Inicializa anel de transmissao (TX) */
    memset(s_tx_ring, 0, sizeof(s_tx_ring));
    uint32_t i;
    for (i = 0; i < ETH_TX_RING_SIZE; i++) {
        s_tx_ring[i].buffer1 = (uint32_t)(uintptr_t)&s_tx_bufs[i][0];
        s_tx_ring[i].buffer2 = 0;
    }
    s_tx_tail = 0;

    /* Inicializa anel de recepcao (RX) */
    memset(s_rx_ring, 0, sizeof(s_rx_ring));
    for (i = 0; i < ETH_RX_RING_SIZE; i++) {
        s_rx_ring[i].status   = RDST_OWN;
        s_rx_ring[i].buf1size = (uint16_t)ETH_RX_BUF_SIZE;
        s_rx_ring[i].buf2size = 0;
        s_rx_ring[i].buffer1  = (uint32_t)(uintptr_t)&s_rx_bufs[i][0];
        s_rx_ring[i].buffer2  = 0;
    }
    s_rx_ring[ETH_RX_RING_SIZE - 1U].buf1size |= RDCTL1_RER;
    s_rx_head = 0;

    /* Registra enderecos base dos aneis DMA */
    s_csr->tdla = (uint32_t)(uintptr_t)&s_tx_ring[0];
    s_csr->rdla = (uint32_t)(uintptr_t)&s_rx_ring[0];

    /* Habilita MAC TX/RX e inicia processos DMA TX/RX */
    s_csr->maccr |= (MACCR_TE | MACCR_RE);
    s_csr->omr   |= (OMR_ST | OMR_SR);

    s_last_link_check_ms = parkrt_millis();
    s_ready = 1;
    return 1;
}

uint8_t parkrt_eth_ready(void)
{
    return s_ready;
}

uint8_t parkrt_eth_link_up(void)
{
    return s_link_up;
}

void parkrt_eth_send_udp(const uint8_t *payload, uint16_t len)
{
    if (!s_ready || s_csr == NULL || payload == NULL || len == 0) return;

    /* Limita payload ao tamanho do buffer TX (512 - 42 bytes de cabecalhos) */
    if (len > (ETH_TX_BUF_SIZE - 42U)) {
        len = (uint16_t)(ETH_TX_BUF_SIZE - 42U);
    }

    uint16_t udpLen = (uint16_t)(8U + len);
    uint16_t ipLen  = (uint16_t)(20U + udpLen);
    uint16_t frmLen = (uint16_t)(14U + ipLen);
    uint16_t txLen  = (frmLen < 60U) ? 60U : frmLen;

    /* Garante exclusao mutua rapida no anel TX entre TaskPainel, TaskApp e TaskLog */
    uint32_t flags = irq_save_disable();

    uint32_t idx = s_tx_tail;
    EthTxDesc *desc = &s_tx_ring[idx];

    /* Aguarda brevemente se o descritor ainda estiver com o DMA (timeout 1,5 ms) */
    if (desc->ctrlstat & TDCS_OWN) {
        uint32_t tw = parkrt_micros();
        while (desc->ctrlstat & TDCS_OWN) {
            if ((parkrt_micros() - tw) > 1500UL) {
                irq_restore(flags);
                return; /* cabo desconectado ou fila cheia: nao trava */
            }
        }
    }

    s_tx_tail = (idx + 1U >= ETH_TX_RING_SIZE) ? 0U : (idx + 1U);
    uint16_t ipId = s_ip_id++;

    uint8_t *pkt = &s_tx_bufs[idx][0];

    /* 1) Cabecalho Ethernet (14 bytes): destino broadcast FF:FF:FF:FF:FF:FF */
    memset(pkt, 0xFF, 6);
    memcpy(pkt + 6, s_local_mac, 6);
    put_be16(pkt + 12, 0x0800U); /* EtherType IPv4 */

    /* 2) Cabecalho IPv4 (20 bytes) */
    uint8_t *ip = pkt + 14;
    ip[0] = 0x45U;          /* Version 4, IHL 5 (20 bytes) */
    ip[1] = 0x00U;          /* DSCP/ECN */
    put_be16(ip + 2, ipLen);
    put_be16(ip + 4, ipId);
    put_be16(ip + 6, 0x0000U); /* Flags / Fragment Offset */
    ip[8] = 64U;            /* TTL */
    ip[9] = 17U;            /* Protocolo UDP */
    ip[10] = 0; ip[11] = 0; /* Checksum zerado antes do calculo */
    memcpy(ip + 12, s_local_ip, 4);
    ip[16] = 255U; ip[17] = 255U; ip[18] = 255U; ip[19] = 255U; /* 255.255.255.255 */
    put_be16(ip + 10, ipv4_checksum(ip, 20U));

    /* 3) Cabecalho UDP (8 bytes) */
    uint8_t *udp = pkt + 34;
    put_be16(udp + 0, PARKRT_UDP_TX_PORT);
    put_be16(udp + 2, PARKRT_UDP_TX_PORT);
    put_be16(udp + 4, udpLen);
    put_be16(udp + 6, 0x0000U); /* Checksum 0 e valido no IPv4 UDP (RFC 768) */

    /* 4) Payload + padding minimo Ethernet (60 bytes) */
    memcpy(pkt + 42, payload, len);
    if (txLen > frmLen) {
        memset(pkt + frmLen, 0, (size_t)(txLen - frmLen));
    }

    /* Entrega o descritor ao DMA e solicita transmissao */
    desc->buf1size = txLen;
    desc->buf2size = 0;
    uint32_t cs = TDCS_OWN | TDCS_FS | TDCS_LS;
    if (idx == (ETH_TX_RING_SIZE - 1U)) {
        cs |= TDCS_TER;
    }
    __asm__ volatile ("" ::: "memory");
    desc->ctrlstat = cs;
    __asm__ volatile ("" ::: "memory");
    s_csr->tpdr = 1UL;

    irq_restore(flags);
}

void parkrt_eth_send_str(const char *str)
{
    if (!s_ready || str == NULL) return;
    size_t len = 0;
    while (str[len] != '\0') len++;
    while (len > 0) {
        uint16_t chunk = (len > 440U) ? 440U : (uint16_t)len;
        parkrt_eth_send_udp((const uint8_t *)str, chunk);
        str += chunk;
        len -= chunk;
    }
}

uint8_t parkrt_eth_poll_cmd(void)
{
    if (!s_ready || s_csr == NULL) return 0;

    /* Verifica hot-plug do cabo a cada 2 s caso o link estivesse caido */
    uint32_t nowMs = parkrt_millis();
    if ((nowMs - s_last_link_check_ms) >= 2000UL) {
        s_last_link_check_ms = nowMs;
        uint8_t prev = s_link_up;
        sync_mac_speed_from_phy();
        (void)prev;
    }

    uint8_t cmdFound = 0;
    uint32_t processed = 0;

    /* Drena pacotes recebidos no anel RX (ate o tamanho do anel) */
    while (processed < ETH_RX_RING_SIZE) {
        EthRxDesc *desc = &s_rx_ring[s_rx_head];
        uint32_t st = desc->status;
        if (st & RDST_OWN) {
            break; /* nenhum quadro pendente */
        }

        uint16_t frmLen = (uint16_t)((st >> 16) & 0x3FFFU);
        const uint8_t *pkt = &s_rx_bufs[s_rx_head][0];

        if ((st & RDST_ES) == 0 &&
            (st & (RDST_FS | RDST_LS)) == (RDST_FS | RDST_LS) &&
            frmLen >= 43U &&
            cmdFound == 0) {
            /* Confere EtherType IPv4 (0x0800), protocolo UDP (17) e porta destino 5006 */
            if (get_be16(pkt + 12) == 0x0800U) {
                uint8_t ihl = (uint8_t)((pkt[14] & 0x0FU) * 4U);
                if (ihl >= 20U && pkt[14 + 9] == 17U && frmLen >= (uint16_t)(14U + ihl + 9U)) {
                    const uint8_t *udp = pkt + 14U + ihl;
                    uint16_t dstPort = get_be16(udp + 2);
                    uint16_t udpLen  = get_be16(udp + 4);
                    if (dstPort == PARKRT_UDP_RX_PORT && udpLen >= 9U) {
                        uint8_t b = udp[8];
                        if (b >= 32U && b <= 126U) {
                            cmdFound = b;
                        }
                    }
                }
            }
        }

        /* Devolve o descritor para o DMA */
        desc->buf1size = (uint16_t)ETH_RX_BUF_SIZE;
        if (s_rx_head == (ETH_RX_RING_SIZE - 1U)) {
            desc->buf1size |= RDCTL1_RER;
        }
        desc->buf2size = 0;
        __asm__ volatile ("" ::: "memory");
        desc->status = RDST_OWN;
        __asm__ volatile ("" ::: "memory");
        s_csr->rpdr = 1UL;

        s_rx_head = (s_rx_head + 1U >= ETH_RX_RING_SIZE) ? 0U : (s_rx_head + 1U);
        processed++;
    }

    return cmdFound;
}

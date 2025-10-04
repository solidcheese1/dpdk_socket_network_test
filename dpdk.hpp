#pragma once

#include <rte_cycles.h>
#include <rte_eal.h>
#include <rte_ethdev.h>
#include <rte_lcore.h>
#include <rte_mbuf.h>
#include <rte_mbuf_core.h>
#include <rte_memory.h>
#include <rte_cycles.h>

#include <vector>

// DPDK parameters
#define RX_RING_SIZE 1024
#define TX_RING_SIZE 1024
#define NUM_MBUFS 8191
#define MBUF_CACHE_SIZE 250
#define RX_BURST_SIZE 128
#define TX_BURST_SIZE 1
#define DPDK_PORT_QUEUE_ID 0


class DPDK
{
   public:
     rte_mempool* mbuf_pool_;
    /**
     * @brief Construct a new DPDK object
     *
     * @param ports this ports will be moved from linux to dpdk
     *
     * To see actual port numbers use 'dpdk-devbin.py -s' command in bash
     */
    DPDK(const std::vector<int>& ports) : port_ids_(ports) {}
    /**
     * @brief start eal and initialize ports
     *
     * @param dpdk_args addition arguments for dpdk (RAM, CPU options, etc.)
     * @return int
     */
    int init(const char* dpdk_args = nullptr)
    {
        int argc = 1;
        const char* init_argv[2] = {"", ""};
        if (dpdk_args)
        {
            argc = 2;
            init_argv[1] = dpdk_args;
        }
        int ret = rte_eal_init(argc, (char**) init_argv);
        if (ret < 0)
            return ret;

        unsigned nb_ports = rte_eth_dev_count_avail();
        if (nb_ports < 1)
        {
            printf("Can't find dpdk ports.");
            return -1;
        }

        mbuf_pool_ = rte_pktmbuf_pool_create("mbuf_pool_", NUM_MBUFS, MBUF_CACHE_SIZE, 0,
                                             RTE_MBUF_DEFAULT_BUF_SIZE, rte_socket_id());

        if (mbuf_pool_ == NULL)
            return -1;

        for (auto port_id : port_ids_)
        {
            if (port_init(port_id, mbuf_pool_) != 0)
            {
                return -1;
            }
        }

        return 0;
    }

    int send_to(int port, unsigned char* msg, unsigned len)
    {
        char* mbuf_data;
        struct rte_mbuf* mbuf;

        // Create a packet
        assert(mbuf_pool_ != NULL);
        mbuf = rte_pktmbuf_alloc(mbuf_pool_);
        if (mbuf == NULL)
        {
            fprintf(stderr, "Can't allocate packet.\n");
            return -1;
        }
        // There is some minimal packet size for dpdk+Mellanox,
        int length = len < 64 ? 64 : len;
        mbuf_data = rte_pktmbuf_append(mbuf, length);
        if (mbuf_data == NULL)
        {
            fprintf(stderr, "Error: rte_pktmbuf_append.\n");
            rte_pktmbuf_free(mbuf);
            return -1;
        }
        memcpy(mbuf_data, msg, len);
        rte_mbuf_sanity_check(mbuf, 1);

        unsigned nb_tx = rte_eth_tx_burst(port, DPDK_PORT_QUEUE_ID, &mbuf, TX_BURST_SIZE);

        if (nb_tx == 0)
        {
            fprintf(stderr, "tx fail.");
            return -1;
        }
        return 0;
    }

    // TODO: log system
    int receive_from(int port, unsigned char* msg, unsigned len)
    {
#define UDP_DATA_OFFSET 42
        struct rte_mbuf* rx_bufs[RX_BURST_SIZE];
        uint16_t nb_rx = 0;
        int cluster_num;

        while (nb_rx == 0)
        {
            nb_rx = rte_eth_rx_burst(port, DPDK_PORT_QUEUE_ID, rx_bufs, RX_BURST_SIZE);
        }

        unsigned char* pkt_data = rte_pktmbuf_mtod_offset(rx_bufs[0], unsigned char*, 0);
        // magic
        cluster_num = pkt_data[11];
        memcpy(msg, pkt_data + UDP_DATA_OFFSET, len);

        rte_pktmbuf_free_bulk(rx_bufs, 1);
        return cluster_num;
    }

    void close()
    {
        for (auto portid : port_ids_)
        {
            printf("Closing port %d...\n", portid);
            int ret = rte_eth_dev_stop(portid);
            if (ret != 0)
                printf("rte_eth_dev_stop: err=%d, port=%d\n", ret, portid);
            rte_eth_dev_close(portid);
        }
        rte_eal_cleanup();
    }

    static int get_mac(int port, uint8_t* buffer)
    {
        struct rte_ether_addr addr;
        int retval = rte_eth_macaddr_get(port, &addr);
        if (retval != 0)
            return retval;
        memcpy(buffer, addr.addr_bytes, 6);
        return 0;
    }

   private:
    int port_init(uint16_t port, struct rte_mempool* mbuf_pool_)
    {
        struct rte_eth_conf port_conf;
        const uint16_t rx_rings = 1, tx_rings = 1;
        uint16_t nb_rxd = RX_RING_SIZE;
        uint16_t nb_txd = TX_RING_SIZE;
        int retval;
        uint16_t q;
        struct rte_eth_dev_info dev_info;
        struct rte_eth_txconf txconf;

        if (!rte_eth_dev_is_valid_port(port))
            return -1;

        memset(&port_conf, 0, sizeof(struct rte_eth_conf));

        retval = rte_eth_dev_info_get(port, &dev_info);
        if (retval != 0)
        {
            fprintf(stderr, "Error during getting device (port %u) info: %s\n", port,
                    strerror(-retval));
            return retval;
        }

        // NOTE: can be tuned according a minimal latency
        if (dev_info.tx_offload_capa & RTE_ETH_TX_OFFLOAD_MBUF_FAST_FREE)
            port_conf.txmode.offloads |= RTE_ETH_TX_OFFLOAD_MBUF_FAST_FREE;

        /* Configure the Ethernet device. */
        retval = rte_eth_dev_configure(port, rx_rings, tx_rings, &port_conf);
        if (retval != 0)
            return retval;

        retval = rte_eth_dev_adjust_nb_rx_tx_desc(port, &nb_rxd, &nb_txd);
        if (retval != 0)
            return retval;

        /* Allocate and set up 1 RX queue per Ethernet port. */
        for (q = 0; q < rx_rings; q++)
        {
            retval = rte_eth_rx_queue_setup(port, q, nb_rxd, rte_eth_dev_socket_id(port), NULL,
                                            mbuf_pool_);
            if (retval < 0)
            {
                printf("TX queue setup failed: %s\n", strerror(-retval));
                return retval;
            }
        }

        txconf = dev_info.default_txconf;
        txconf.offloads = port_conf.txmode.offloads;
        /* Allocate and set up 1 TX queue per Ethernet port. */
        for (q = 0; q < tx_rings; q++)
        {
            retval = rte_eth_tx_queue_setup(port, q, nb_txd, rte_eth_dev_socket_id(port), &txconf);
            if (retval < 0)
                return retval;
        }

        /* Starting Ethernet port. 8< */
        retval = rte_eth_dev_start(port);
        /* >8 End of starting of ethernet port. */
        if (retval < 0)
            return retval;

        /* Display the port MAC address. */
        struct rte_ether_addr addr;
        retval = rte_eth_macaddr_get(port, &addr);
        if (retval != 0)
            return retval;

        fprintf(stderr,
                "Port %u MAC: %02" PRIx8 " %02" PRIx8 " %02" PRIx8 " %02" PRIx8 " %02" PRIx8
                " %02" PRIx8 "\n",
                port, RTE_ETHER_ADDR_BYTES(&addr));

        /* Enable RX in promiscuous mode for the Ethernet device. */
        retval = rte_eth_promiscuous_enable(port);
        /* End of setting RX port in promiscuous mode. */
        if (retval != 0)
            return retval;

        return 0;
    }

    std::vector<int> port_ids_;
    
};



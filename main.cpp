#include "dpdk.hpp"

#include <sstream>

#include <vector>

#include <iostream>

#include <stdio.h>

#include <string>

#include <arpa/inet.h>

#include <errno.h>

#include <net/if.h>

#include <netinet/if_ether.h>

#include <netpacket/packet.h>

#include <pwd.h>

#include <stdio.h>

#include <stdlib.h>

#include <string.h>

#include <sys/ioctl.h>

#include <sys/socket.h>

#include <unistd.h>

#include <stdint.h>

#include <chrono>

#include <map>

#include <thread>

#include <fstream>

#include <iostream>

#include <mutex>

#include <set>


using namespace std;

const char * synh_interface = "enp1s0f1np1";
const char * wave_interface = "enp1s0f0np0";
map<string,int> n_sent_packs_dpdk;
map<string, map<int,vector<int>>> lost_packs_nums;
vector < string > probes;
set < int > sent_nums;
mutex mtx;
int port = 1;
double n_secs = 600;
int recv_timeout = 1; //timeout for 1 pscket recv
vector < int > packet_sizes = {
  64,
  128,
  256,
  400,
  512,
  800,
  1024,
  1400
};
map < string, map < int, pair < int, int >>> probes_results;
map < string, map < int, pair < int, int >>> probes_results_dpdk;
vector < int > sockets;
vector < struct sockaddr_ll > senders;
vector < struct sockaddr_ll > receivers;
vector < uint8_t * > sock_packets;
vector < uint8_t * > dpdk_packets;
uint32_t payload = htonl(0xdeadbeef);
uint16_t ethertype = htons(0x0800);
int n_probes;
uint8_t dest_mac_adr_synth[6] = {
  0x10,
  0xE2,
  0xD5,
  0x00,
  0x00,
  0x00
};

uint8_t source_mac_adr_synh[6] = {
  0xE8,
  0xEB,
  0xD3,
  0x4D,
  0xAB,
  0x03
}; //port 1

uint8_t source_mac_adr_wave[6] = {
  0xE8,
  0xEB,
  0xD3,
  0x4D,
  0xAB,
  0x02
};

uint8_t dest_mac_adr_wave[6] = {
  0x10,
  0xE2,
  0xD5,
  0x00,
  0x01,
  0x00
};

string run_cmd(string cmd) {
  string out;
  FILE * f = popen(cmd.c_str(), "r");
  if (!f) return out;
  char buf[512];
  while (fgets(buf, sizeof(buf), f)) out += buf;
  pclose(f);
  return out;
};

DPDK init_dpdk(int port) {
  std::vector < int > ports = {
    port
  };
  DPDK dpdk(ports);
  if (dpdk.init(nullptr) < 0) {
    printf("Failed to initialize DPDK\n");
  }
  rte_eth_promiscuous_enable(port);

  return dpdk;

}

void allocate_memory_for_packets(size_t load_size, int probe_num) {
  sock_packets.clear();
  dpdk_packets.clear();
  size_t packet_size = load_size - 4;
  size_t packet_len = 6 + 6 + 2 + 4 + packet_size;
  uint8_t * sense_bytes = new uint8_t[packet_size];
  uint8_t dest_mac_adr_synth_local[6] = {
    0x10,
    0xE2,
    0xD5,
    0x00,
    0x00,
    0x00
  };
  uint8_t dest_mac_adr_wave_local[6] = {
    0x10,
    0xE2,
    0xD5,
    0x00,
    0x01,
    0x00
  };
  while (probe_num < probes.size()) {
    uint8_t * pack_sock = new uint8_t[packet_len];
    uint8_t * pack_dpdk = new uint8_t[packet_len];
    dest_mac_adr_wave_local[5] = static_cast < uint8_t > (probe_num);
    dest_mac_adr_synth_local[5] = static_cast < uint8_t > (probe_num);
    memcpy(pack_sock, dest_mac_adr_wave_local, 6);
    memcpy(pack_sock + 6, source_mac_adr_wave, 6);
    memcpy(pack_sock + 12, & ethertype, 2);
    memcpy(pack_sock + 14, & payload, 4);
    memcpy(pack_sock + 18, sense_bytes, packet_size);

    memcpy(pack_dpdk, dest_mac_adr_synth_local, 6);
    memcpy(pack_dpdk + 6, source_mac_adr_synh, 6);
    memcpy(pack_dpdk + 12, & ethertype, 2);
    memcpy(pack_dpdk + 14, & payload, 4);
    memcpy(pack_dpdk + 18, sense_bytes, packet_size);
    sock_packets.push_back(pack_sock);
    dpdk_packets.push_back(pack_dpdk);

    probe_num++;
  }
  delete[] sense_bytes;

}

void print_packets(struct rte_mbuf * rx_bufs[RX_BURST_SIZE], uint16_t nb_rx) {
  for (int i = 0; i < nb_rx; i++) {
    struct rte_mbuf * mbuf = rx_bufs[i];
    cout << dec << "Packet_len from rx_buf " << i << " " << mbuf -> pkt_len << endl;
    cout << dec << "Data_len from rx_buf " << i << " " << mbuf -> data_len << endl;
    cout << dec << "Port from rx_buf " << i << " " << mbuf -> port << endl;
    cout << dec << "Numer of segments nb_segs from rx_buf " << i << mbuf -> nb_segs << endl;
    char * data = rte_pktmbuf_mtod(mbuf, char * );
    uint16_t data_len = rte_pktmbuf_data_len(mbuf);

    printf("Packet %d: length=%u bytes\n", i, data_len);
    for (int j = 0; j < data_len && j < 64; j++) {
      printf("%02x ", (unsigned char) data[j]);
      if ((j + 1) % 16 == 0)
        printf("\n");
    }
    printf("\n\n");
  }
}

vector < string > get_probes(string probes_out) {
  istringstream ss(probes_out);
  string line;
  vector < string > probes;
  bool first = true;
  while (getline(ss, line)) {
    if (line.empty()) continue;
    if (first) {
      first = false;
      continue;
    }
    istringstream ls(line);
    string name;
    if (ls >> name) probes.push_back(name);
  }
  return probes;
}

void load_firmware(string & probe, string & bitstream_adr, int bitstream_num) {
  string com = "ecpdap program -p " + probe + " --freq 5000 " + bitstream_adr + "/mirror_" + to_string(bitstream_num) + ".bit";
  int ret = system(com.c_str());
  std::this_thread::sleep_for(std::chrono::seconds(30)); //need to wait to make dest available
}

void reset_firmware(string & probe) {
  string com = "ecpdap  reload  -p  " + probe;
  int ret = system(com.c_str());
}

int dpdk_send(int n_packages, size_t load_size, DPDK & dpdk) {
  size_t packet_size = load_size - 4;
  size_t packet_len = 6 + 6 + 2 + 4 + packet_size;
  int position = 0;
  while (position < dpdk_packets.size()) {
    if (dpdk.send_to(port, (unsigned char * ) dpdk_packets[position], packet_len) != 0) {
      printf("Send failed\n");
      return -2;
    }
    {
      lock_guard<mutex> lock(mtx);
      n_sent_packs_dpdk[probes[position]] = n_sent_packs_dpdk[probes[position]] +1;
    }
    uint8_t plis_num;
    memcpy( & plis_num, dpdk_packets[position] + 5, 1);
    position++;
  }

  return 0;

}

int dpdk_reciever(size_t load_size) {
  set < int > recved_ans;
  uint16_t nb_rx = 0;
  struct rte_mbuf * rx_bufs[RX_BURST_SIZE];
  auto cycle_recv_start = std::chrono::steady_clock::now();
  while (recved_ans.size() < sent_nums.size()) {
    nb_rx = 0;
    while (nb_rx == 0) {
      nb_rx = rte_eth_rx_burst(port, DPDK_PORT_QUEUE_ID, rx_bufs, RX_BURST_SIZE);
      auto tim_in_cycle = std::chrono::steady_clock::now();
      double recv_cycle_time = (std::chrono::duration_cast < std::chrono::microseconds > (tim_in_cycle - cycle_recv_start).count()) / 1000000.0;
      if (recv_cycle_time > recv_timeout) {
        break;
      }
    }
    if (nb_rx == 0) {
      break;
    }
    for (int i = 0; i < nb_rx; i++) {
      struct rte_mbuf * mbuf = rx_bufs[i];
      char * pkt_data = rte_pktmbuf_mtod(mbuf, char * );
      uint32_t dead_beef;
      if (pkt_data + 14 != nullptr) {
        memcpy( & dead_beef, pkt_data + 14, 4);
        if (ntohl(payload) == ntohl(dead_beef)) {
          cout << "Mirrorred package" << endl;
          uint8_t plis_num;
          memcpy( & plis_num, pkt_data + 11, 1);
          if (sent_nums.count(static_cast < int > (plis_num)) != 0) {
            recved_ans.insert(static_cast < int > (plis_num));
          }
        }

      }
    }
    int v = 0;
    while (v < nb_rx) {
      if (rx_bufs[v] != nullptr) rte_pktmbuf_free(rx_bufs[v]);
      rx_bufs[v] = nullptr;
      v++;
    }
  }
  for (auto & elt: sent_nums) {
    if (recved_ans.count(elt) != 0) {
      probes_results_dpdk[probes[elt]][load_size].first = probes_results_dpdk[probes[elt]][load_size].first + 1;
    } else {
      probes_results_dpdk[probes[elt]][load_size].second = probes_results_dpdk[probes[elt]][load_size].second + 1;
      lost_packs_nums[probes[elt]][load_size].push_back(n_sent_packs_dpdk[probes[elt]]);
    }
  }

}

int socket_send(int position, int n_packages, size_t load_size, int & sock_recv, int & sock_fail) {
  size_t packet_size = load_size - 4;
  size_t packet_len = 6 + 6 + 2 + 4 + packet_size;
  uint8_t buf[2048];
  int n_p = 0;
  while (n_p < n_packages) {
    bool recved = false;
    ssize_t sent = sendto(sockets[position], sock_packets[probes.size() - position - 1], packet_len, 0, (struct sockaddr * ) & senders[position], sizeof(senders[position]));
    if (sent < 0) {
      perror("sendto");
    }
    double recv_time = 0;
    while (true) {
      auto t0 = std::chrono::steady_clock::now();
      ssize_t r = recv(sockets[position], buf, sizeof(buf), 0);
      auto t1 = std::chrono::steady_clock::now();
      double delta_recv = (std::chrono::duration_cast < std::chrono::microseconds > (t1 - t0).count()) / 1000000.0;
      recv_time = recv_time + delta_recv;
      if (r < 0) {
        perror("recv");
        cout << "Not received " << endl;
      } else {
        if (r == sent) {
          uint32_t dead_beef;
          memcpy( & dead_beef, buf + 14, 4);
          if (ntohl(payload) == ntohl(dead_beef)) {
            cout << "Mirrorred packege" << endl;
            sock_recv++;
            recved = true;
            break;
          } else {
            cout << "Fake package " << endl;
          }

        }
      }
      if (recv_time > recv_timeout) {
        break;
      }
    }
    if (!recved) {
      sock_fail++;

    }

    n_p = n_p + 1;

  }
  return 0;

}

int create_socket(int & sock, struct sockaddr_ll & sender, struct sockaddr_ll & receiver, int bitstream_num) {
  uint8_t dest_mac_adr_wave_local[6] = {
    0x10,
    0xE2,
    0xD5,
    0x00,
    0x01,
    0x00
  };
  dest_mac_adr_wave_local[5] = static_cast < uint8_t > (bitstream_num);
  timeval tv;
  tv.tv_sec = 1;
  tv.tv_usec = 0;
  sock = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
  if (sock < 0) {
    perror("socket");
    close(sock);
    cout << "Socket creation error " << endl;
    return 1;
  }
  int res = setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, & tv, sizeof(tv));
  if (res < 0) {
    cout << "Error in setting timeout " << endl;
  }

  struct ifreq ifr;
  memset( & ifr, 0, sizeof(ifr));
  strncpy(ifr.ifr_name, wave_interface, IFNAMSIZ - 1);
  res = ioctl(sock, SIOCGIFINDEX, & ifr);
  if (res < 0) {
    perror("ioctl");
    cout << "Error in receiving interface index " << endl;
    close(sock);
    return -1;
  }
  int ifindex = ifr.ifr_ifindex;
  memset( & sender, 0, sizeof(sender));
  sender.sll_family = AF_PACKET;
  sender.sll_ifindex = ifindex;
  sender.sll_halen = ETH_ALEN;
  memcpy(sender.sll_addr, dest_mac_adr_wave_local, 6);

  memset( & receiver, 0, sizeof(receiver));
  receiver.sll_family = AF_PACKET;
  receiver.sll_ifindex = ifindex;
  receiver.sll_protocol = htons(ETH_P_ALL);
  res = bind(sock, (struct sockaddr * ) & receiver, sizeof(receiver));
  if (res < 0) {
    perror("bind");
    cout << "Cant bind socket " << endl;
    close(sock);
    return -1;
  }
  memset( & sender, 0, sizeof(sender));
  sender.sll_family = AF_PACKET;
  sender.sll_ifindex = ifindex;
  sender.sll_halen = ETH_ALEN;
  memcpy(sender.sll_addr, dest_mac_adr_wave_local, 6);
  return 0;

}
int main(int argc, char * argv[]) {
  int bitstream_num;
  n_probes = stoi(argv[1]);
  int port = 1;
  DPDK dpdk = init_dpdk(port);
  std::map<std::string, int> zerowed;
 // n_sent_packs_dpdk
  string bitstream_adr = argv[2];
  std::vector < std::thread > threads;
  std::vector < std::thread > loads;
  map < int, pair < int, int >> new_map;
  for (auto & siz: packet_sizes) {
    new_map[siz] = make_pair(0, 0);
  }

  string probes_out = run_cmd("ecpdap probes");
  probes = get_probes(probes_out);
  struct sockaddr_ll empty_sockaddr_ll = {};
  int position = probes.size() - n_probes;
  receivers.assign(probes.size(), empty_sockaddr_ll);
  senders.assign(probes.size(), empty_sockaddr_ll);
  sockets.assign(probes.size(), 0);
  while (position < probes.size()) {
    map<int,vector<int>> empty;
    empty.clear();
    zerowed[probes[position]] = 0;
    probes_results[probes[position]] = new_map;
    probes_results_dpdk[probes[position]] = new_map;
    lost_packs_nums[probes[position]] = empty;
    sent_nums.insert(position);
    create_socket(sockets[position], senders[position], receivers[position], position);
    loads.emplace_back(load_firmware, ref(probes[position]), ref(bitstream_adr), position);
    for (auto & elt: packet_sizes) {
      probes_results_dpdk[probes[position]][elt] = make_pair(0, 0);
    }
    position++;
  }
  for (auto & elt: loads) {
    elt.join();
  }
  for (auto & elt: packet_sizes) {
    n_sent_packs_dpdk = zerowed;
    position = probes.size() - n_probes;
    allocate_memory_for_packets(elt, position);
    auto t_start = std::chrono::steady_clock::now();
    while (true) {
      int n_packages = 1;
      size_t load_size = elt;
      position = probes.size() - n_probes;
      vector < thread > socket_sends;
      while (position < probes.size()) {
        socket_sends.emplace_back(socket_send, position, n_packages, load_size, std::ref(probes_results[probes[position]][elt].first), std::ref(probes_results[probes[position]][elt].second));
        position++;
      }
      thread t2(dpdk_send, n_packages, load_size, ref(dpdk));
      thread t3(dpdk_reciever, load_size);
      t2.join();
      t3.join();
      for (auto & t: socket_sends) {
        t.join();
      }
      socket_sends.clear();
      auto t_finish = std::chrono::steady_clock::now();
      double working_time = (std::chrono::duration_cast < std::chrono::microseconds > (t_finish - t_start).count()) / 1000000.0;
      cout << dec << "working time is " << working_time << endl;
      if (working_time > n_secs) {
        break;
      }
    }

    for (auto & p: dpdk_packets) {
      delete[] p;
    }
    for (auto & p: sock_packets) {
      delete[] p;
    }
  }
  cout << "printing stats " << endl;
  for (auto & pr: probes_results) {
    cout << pr.first << endl;
    for (auto & s: pr.second) {
      cout << "     Size: " << s.first << endl;
      cout << "     Socket: " << " suc " << s.second.first << " fail " << s.second.second << endl;
      cout << "     DPDK: " << " suc " << probes_results_dpdk[pr.first][s.first].first << " fail " << probes_results_dpdk[pr.first][s.first].second << endl;
      cout << endl;

    }

  }

  std::ofstream outfile("output.txt", ios::trunc);
  for (auto & pr: probes_results) {
    outfile << pr.first << endl;
    for (auto & s: pr.second) {
      outfile << "     Size: " << s.first << endl;
      outfile << "     Socket: " << " suc " << s.second.first << " fail " << s.second.second << endl;
      outfile << "     DPDK: " << " suc " << probes_results_dpdk[pr.first][s.first].first << " fail " << probes_results_dpdk[pr.first][s.first].second << endl;
      outfile << endl;

    }

  }
  for(auto &elt :  lost_packs_nums){
    outfile << elt.first << endl;
    for(auto& siz : elt.second){
      outfile << "    Size: " << siz.first << endl;
      outfile << "      Lost Packets: ";
      for(auto &pack : siz.second){
        outfile << pack << " ";
      }
      outfile << endl;

    }
  }
  position = probes.size() - n_probes;
  while (position < probes.size()) {
    reset_firmware(probes[position]);
    position++;

  }
  dpdk.close();
  return 0;

}
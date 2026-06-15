#ifndef MIP_H
#define MIP_H

#include <stdint.h>
#include <stdlib.h>	/* free */
#include <stdio.h>	/* printf */
#include <unistd.h>	/* fgets */
#include <string.h>	/* memset */
#include <sys/socket.h>	/* socket */
#include <fcntl.h>
#include <sys/epoll.h>		/* epoll */
#include <linux/if_packet.h>	/* AF_PACKET */
#include <net/ethernet.h>	/* ETH_* */
#include <arpa/inet.h>	/* htons */
#include <ifaddrs.h>	/* getifaddrs */
#include <string.h> 
#include <stdbool.h>
#include <sys/un.h>

// my own header-files
#include "ping.h"
#include "routing.h"

/* MACROS */

#define MAX_EVENTS	10 // max events for epoll
#define MAX_IF		16 //max interfaces
#define ETH_BROADCAST {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}
#define ETH_P_MIP 0x88B5 
// constants for mip_arp.type
#define ARP_REQUEST 1
#define ARP_RESPONSE 0
// constants for sdu_type (ping and routing found in corresponding header-files) 
#define MIP_ARP 1

// default TTL when upper layers sets it to 0
#define TTL 8

/*
  struct msghdr {
             void            *msg_name;      // optional address 
             socklen_t       msg_namelen;    // size of address 
             struct          iovec *msg_iov; // scatter/gather array 
             int             msg_iovlen;     // # elements in msg_iov 
             void            *msg_control;   // ancillary data, see below 
             socklen_t       msg_controllen; // ancillary data buffer len 
             int             msg_flags;      // flags on received message 
     };
*/
/* 
  struct iovec{
  void * iov_base; // startaddresse for minneområde
  ssize_t iov_len; // antall bytes som skal leses fra minnestart
} 
*/
/*
struct sockaddr_ll {
               unsigned short sll_family;   // Always AF_PACKET
               unsigned short sll_protocol; // Physical-layer protocol
               int            sll_ifindex;  // Interface number
               unsigned short sll_hatype;   // ARP hardware type
               unsigned char  sll_pkttype;  // Packet type
               unsigned char  sll_halen;    // Size of address
               unsigned char  sll_addr[8];  // Physical-layer address
           };
*/
/*
  struct sockaddr_un {
                sa_family_t sun_family;               // AF_UNIX
                char        sun_path[108];            // Pathname
            };
*/

struct mip_header{
	unsigned int dest_addr: 8;
	unsigned int src_addr: 8;
	unsigned int ttl:4;
	unsigned int sdu_len:9;
	unsigned int sdu_type:3;
};

// MIP-ARP SDU  message format, for response and request:  
struct mip_arp{
	unsigned char address; 
	unsigned int type : 1; // 0 - request, -1 resons
	unsigned int /* padding */ : 23; 
};
/** 
 * Struct for MIP:MAC mapping.  
 * valid: this entry has been filled with real data
 * ifindex: the interrace index used by the corresponding host
 */
struct mip_mac{
	uint8_t mip;  
	uint8_t mac[6]; 
  bool valid; 
  int ifindex; 
};
// from plenaries
/**
 * dst_addr: destination mac address
 * src_addr: source mac address
 * eth_proto: protocol for ethernet
 */
struct ether_frame {
	uint8_t dst_addr[6];
	uint8_t src_addr[6];
	uint16_t eth_proto; // should be 0x88B5 for mip-communication
} __attribute__((packed));

// from plenary
/**
 * addr: array of all interfaces found when initialized 
 * rsock: raw socket
 * ifn: number of interfaces found when initialized
 * TODO: add other sockets to this, to make function definitions cleaner
 */
struct ifs_data {
    struct sockaddr_ll addr[MAX_IF];
    int rsock;
    int ping_sock; 
    int routing_sock; 
    int ifn;
};

/*  TODO update description if new version works. 
 * Constructs and sends a mip-arp respons
 * ifs: struct that has the local interfaces and our raw socket. 
 * request_eth: the ether frame from the mip arp request received that prompted this function call
 * request_mip: the mip header from the mip arp request
 * request_arp: the arp request message struct 
 * interface: the interface we got the request on
 * 
 * returns -1 if there is an error
 */
int send_mip_arp_response(struct ifs_data * ifs, struct msghdr *req_msg);
/* 
 * Constructs and sends a mip-arp request
 * mip: the mip-address to look up
 * ifs: struct that has the local interfaces and our raw socket.  
 * 
 * returns -1 if there is an error.  
 */
int send_mip_arp_request(int mip, struct ifs_data * ifs);
/*
 * Handles command-line arguments.
 * Checks that the input is valid, 
 * and prints usage and exits the program if it's not.
 */
void handle_cl(int argc, char * argv[]);

/**
 * Copied from plenaries: 
 * Adds all interfaces that have family AF_PACKET and is not a loopback interface, into our struct ifs
 */
void get_mac_from_interfaces(struct ifs_data *ifs);
/**
 * Reads a message from the raw_socket and calls the corresponding method based on what type of message it is. 
 * If its an ARP-response or -request meant for this deamon, it updates the ARP-cache. 
 * ifs: struct that has all the interfaces
 * TODO just remove: ? ping_mip: the mip-address of the waiting ping_msg (in case the e packet is an arp response needed to send the ping_msg) 
 * 
 * return -1 for error, 1 for success, 2 if the message was an arp response we needed to send a ping message
 */
int handle_e_packet(struct ifs_data *ifs);

/*
 * **Function copied from plenary** 
 * Print MAC address in hex format
 * addr: pointer to the array holding the address
 * len: number of bytes to read
 * addr must at least have length len
 */
void print_mac_addr(uint8_t *addr, size_t len);

/*
 * Checks the cache if we have the macaddress corresponding to the mip-address.
 * mip: the address to look up
 * 
 * returns true if mip is in the cache, false otherwise
 */
bool have_mac_address(uint8_t mip);

/**
 * Receives message form the unix socket, makes the mip header and ethernet header and send it over the ethernet
 * ifs: struct that has all the interfaces 
 * connected_sd: descriptor for the unix socket that ping application is connected to
 * ping_msg: pointer a ping_message
 * 
 * return 1 for success,  -1 for error 
 * 
 */
int send_ping_down(struct ifs_data *ifs, struct ping_msg*, struct routing_msg * routing_msg);

/**
 * Sends ping message to the application 
 * 
 *  return -1 for errror, 1 for success
 */
int send_ping_up(int connected_sd, struct ping_msg*ping, struct mip_header *mip); 

/** TODO 
 * sends routing request to the routing daemon
 * routing_sock: descriptor of the socket connected to the routing daemon 
 * goal_mip: mip-address of the node we want to reach
 * 
 * return -1 for error
 */
int send_routing_request(int routing_sock, uint8_t goal_mip);

/** 
 * TODO <3
 * Sends hello message over all interfaces
 * 
 * ifs: struct containing sockets and sockaddr_ll for all interfaces
 * routing_msg: the hello message to be sent
 * 
 * returns 1
 */
int send_hello_down(struct ifs_data *ifs, struct routing_msg routing_msg); 

/**
 * returns 
 */
int send_update_down(struct ifs_data *ifs, struct update_msg *update); // TODO should free the message after sending<3

/**
 * TODO used or remove? spent so much time on this, argh (but a lot of learning<3 )
 */
int populate_msg(struct msghdr * msg, struct iovec * msgvec, struct ether_frame * ether_frame, struct mip_header * mip_header,struct sockaddr_ll * so_name , struct ifs_data * ifs,  int type, int ttl, uint8_t dest_mip);

/**
 * TODO used or remove? 
 * Utility function - iterates over the list to find the interface-index
 * ifs: struct containing a list over all found interfaces, and sockets
 * dest_mip: mip-address of the node we are trying to reach
 * 
 * returns the ifindex, or -1 if it couldn't find anything. 
 */
int get_ifindex(struct ifs_data * ifs, int dest_mip);
# endif

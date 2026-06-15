#ifndef ROUTING_H
#define ROUTING_H

// all imports from mip.h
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
#include <time.h>

/* ====== MACROS ====== */

// number of hosts we need room for in our table
#define MAX_HOSTS 10
#define MAX_R_EVENTS 10 // ? 

// types of routing messages
#define HELLO_MSG 1
#define UPDATE_MSG 2
#define ROUTING_REQUEST 3
#define ROUTING_RESPONSE 4
#define SDU_ROUTING 4 

// time intervals 
#define HELLO_INTERVAL 3 // TODO consider proper
#define TIMEOUT_INTERVAL 2*HELLO_INTERVAL
#define UPDATE_INTERVAL 10

// To easily get the size of the update-message when allocating memory. 
#define UPDATE_MSG_SIZE(len) (sizeof(struct update_msg) + len * sizeof(struct update_entry))



/* ====== STRUCTS ====== */

/**
 * from plenary
 * enum for nodestates
 */
typedef enum {
	INIT, 
	CONNECTED,
	DISCONNECTED
} node_state_t;

/**
 * Struct for the routing table
 * goal_node: MIP-address of the goal host
 * cost: number of hops needed. 
 * first_hop: MIP-address of the node we route the package through
 * valid: 1 if we have made an entry for this mip-address, else 0
 */
struct next_hop{
    uint8_t goal_node; 
    uint8_t cost;
    uint8_t first_hop; 
    uint8_t valid; // = (struct_filled_in) ? 1 : 0
};

/** 
 * struct for keeping the state of neighbours 
 * last_hello: the time of the last received hello
 * state: enum describing the state
 * address: the mip-address of the neighbour
 */
typedef struct neighbour{
    time_t last_hello; 
    node_state_t state; 
    uint8_t address;
} Neighbour;

/**
 * struct for intra-host messages, used as header for update-messages
 * 
 * local_mip: mip-address of sender
 * ttl: time to live. Routing daemon should set this number TODO something about number of hops or 255 if the goal node is unreachable
 * type: type of message. REQ for request, RSP for response, HEI for hello, UPD for update, INI for init (first message from mipd to inform the routing daemon of its own mip-address) 
 * goal_mip: the mip-address we're looking for a route for when its a request. mip-address of the next-hop if its a response. 255 if its a HELLO 
 */
struct routing_msg{
    uint8_t sender_mip; 
    uint8_t ttl; 
    char type[3]; 
    uint8_t goal_mip; 
    uint16_t padding;  // used for size/4 if its an update-message. 
};

/**
 * used for sending updates to neighbours
 * 
 * mip_addr: mip-address of the goal node
 * cost: cost for reaching the goal node
 */
struct update_entry{
    uint8_t mip_addr; 
    uint8_t cost;
};
/**
 * used for sending updates 
 * 
 * hdr: the routing_msg struct to inform about type and length of message
 * length: number of entries in the array
 * array: consists of *length* number of update entries
 */
struct update_msg{
    struct routing_msg hdr; 
    uint8_t length; 
    struct update_entry array[]; 
};

/* ====== FUNCTIONS ====== */

/**
 * populates the struct and sends the hello-message to the layer below
 * sock: the connected socket to the layer below
 */
int send_hello(int sock);

/**
 * registers new neighbour and/or updates the last_hello_time
 * 
 * mip: the mip-address we received a hello from
 * time: the time we received the message
 * 
 * return 2 if there has been a change in routing table
 */
int register_hello(uint8_t mip, time_t time);

/**
 * looks up the mip address in the routing table to find next hop 
 * 
 * goal_mip: the mip address we are trying to reach.
 * 
 * returns the mip address of next hop, or 255 if it's unreachable. 
 */
uint8_t find_next_hop(uint8_t goal_mip);

/**
 * Utility function: returns true or false if we have the neighbour registered with the address mip.
 */
bool have_neighbour(uint8_t mip);

/**
 * checks if any of our neighbours have timed out 
 * 
 * current_time: time to use when comparing last hello 
 * 
 * returns the number of neighbours that have timed out
 */
int timeout_check(time_t current_time);

/** 
 * updates the routing table. is called when we receive a routing update from a neighbour.
 * 
 * update: the update message received form a neghbour
 * 
 * returns true if there was made any changes, false otherwise
*/
bool update_routing(struct update_msg * update);

/**
 * Updates our routing table as it fills the update struct with the relevant entries
 * 
 * neighbour: the mip address of the neighbour we are sending this update to
 * update: pointer to the struct we are filling with routing information
 */
void make_periodic_update(uint8_t neighbour, struct update_msg * update);

/**
 * populates the response struct and sends it to the layer below
 * socket: the connected unix socket to the layer below
 * routing_msg: the request message we are answering
 * next_hop: the mip address of the next hop (the answer to the request) 
 */
int send_response(int socket, struct routing_msg routing_msg, uint8_t next_hop);

/** 
 * utility function
 * prints all neighbours and their state
 */
void print_neighbours();

/**
 * utility function
 * prints all valid entries in the table
 */
void print_routing_table();

/**
 * utility function used for printing node statesxw
 * state: the state enum
 * returns a string with the name of the enum
 */
char * get_state(node_state_t state);

#endif /* ROUTING */
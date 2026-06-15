#ifndef PING_H
#define PING_H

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
// #include <ifaddrs.h>	/* getifaddrs */ // probably not needed for the pings? 
#include <string.h> 
#include <stdbool.h>
#include <sys/un.h>
#include <time.h>
# include <errno.h>

/*
struct sockaddr_un {
               sa_family_t sun_family;               // AF_UNIX
               char        sun_path[108];            // Pathname
           };
*/

// max applicaation events
#define MAX_APP_EVENTS	1
#define MAX_MSG_SIZE 512
#define SDU_PING 2

struct ping_msg{
    uint8_t mip; 
    uint8_t ttl; 
    char msg[MAX_MSG_SIZE - 2]; 
};


#endif /* PING_H */
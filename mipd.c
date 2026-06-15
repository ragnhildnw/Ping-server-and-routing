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
#include "mip.h"
#include "queue.h"

static struct mip_mac *mac_table; 
static bool debug = false; 
static char * msg_usage = "\n\nusage: mipd [-h] [-d] <socket_upper> <MIP address>\n\n-h: prints usage and exits\n-d: debug options on\nsocket upper: pathname\nMIP-address: address to assign to this host. Addresse range: 0 - 254\n\n\n";
static uint8_t local_mip; 
static struct queue * message_queue; // head_pop and tail_push 


// mipd [-h] [-d] <socket_upper> <MIP address>
int main(int argc, char *argv[]){
	// Handle command line arguments:
	handle_cl(argc, argv);
	local_mip = atoi(argv[argc - 1]);
	char * unix_path = argv[argc - 2]; 

	int listen_sd, raw_sock, rc; 
	struct ifs_data local_ifs; // struct for interfaces and sockets.
	struct epoll_event r_ev,u_ev, events[MAX_EVENTS]; 
	int epollfd;
	struct mip_mac mac[255] = {0};
	mac_table = mac;  

	// Raw socket
	raw_sock = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_MIP)); 
	if (raw_sock == -1){
		perror("socket");
		exit(EXIT_FAILURE);
	}
	
	get_mac_from_interfaces(&local_ifs);
	printf("Number of interfaces: %d\n", local_ifs.ifn);
	local_ifs.rsock = raw_sock; 
	if (debug) { puts("My MAC-address(-es): "); for (int i = 0; i < local_ifs.ifn; i++){ print_mac_addr(local_ifs.addr[i].sll_addr, 6);} }
	// to easily check if a socket has been initialized
	/* local_ifs.routing_sock = -1; 
	local_ifs.ping_sock = -1;  */ // TODO changed back to uninitialized(0); 

	// UNIX socket for connecting to upper layer
	struct sockaddr_un unix_sock; 
	memset(&unix_sock, 0, sizeof(struct sockaddr_un));

	listen_sd = socket(AF_UNIX, SOCK_SEQPACKET, 0); 
	if (listen_sd	== -1) {
		perror("socket");
		close(raw_sock);
		exit(EXIT_FAILURE);
	}

	unix_sock.sun_family = AF_UNIX;
	strncpy(unix_sock.sun_path, argv[argc - 2], sizeof(unix_sock.sun_path) - 1); 

	unlink(unix_path); 

	rc = bind(listen_sd, (const struct sockaddr*)&unix_sock, sizeof(unix_sock));
	if (rc == -1){
		perror("bind");
		close(raw_sock);
		close(listen_sd);
		exit(EXIT_FAILURE);
	}

	// epoll
	epollfd = epoll_create1(0); 
	if (epollfd == -1) {
		perror("epoll_create1");
		close(raw_sock); close(listen_sd); unlink(unix_path);
		exit(EXIT_FAILURE);
	}

	rc = listen(listen_sd, 5); // marks it as passive, waits for connections.
	if (rc == -1){
		perror("listen");
		close(raw_sock); close(listen_sd); unlink(unix_path);
		exit(EXIT_FAILURE);
	}
	
	// add raw socket to epoll 
	r_ev.events = EPOLLIN; 
	r_ev.data.fd = raw_sock;
	if (epoll_ctl(epollfd, EPOLL_CTL_ADD, raw_sock, &r_ev) == -1) {
		perror("epoll_ctl: raw_sock");
		close(raw_sock); close(listen_sd); unlink(unix_path);
		exit(EXIT_FAILURE);
	}
	// add unix socket to epoll
	u_ev.events = EPOLLIN|EPOLLHUP; 
	u_ev.data.fd = listen_sd; 
	if (epoll_ctl(epollfd, EPOLL_CTL_ADD, listen_sd, &u_ev) == -1){
		perror("epoll_ctl: unix_sock");
		close(raw_sock); close(listen_sd); unlink(unix_path);
		exit(EXIT_FAILURE);
	}
	// struct ping_msg waiting_ping = {0}; //TODO use queue instead 
	message_queue = queue_create(); // head_pop and tail_push 

	int connected_sd; 

	while(true){
		if (debug) printf("\nIn epoll loop\n");
		int s_ready = epoll_wait(epollfd, events, MAX_EVENTS, -1);
		if (s_ready == -1){
			perror("epoll_wait");
			break; 
		}
		// Checks every returned event and check which socket it is to pass it on to the appropriate function 
		for (int i = 0; i < s_ready; i++){
		
			if (events[i].data.fd == raw_sock){ // From raw socket -> ethernet
				// TODO is this really
				if (debug) fprintf(stderr, "[epoll loop] - Getting som data from raw socket\n");
				rc = handle_e_packet(&local_ifs);
				if (rc < 1){
					perror("recv");
					break;
				}
				// TODO is this relevant with routing? 
				/* if (rc == 2) {
					struct ping_msg *ping = (struct ping_msg *)queue_head_pop(message_queue);
					send_ping_down(&local_ifs, ping, ping->mip); // TODO error handling here? 
				} */
			}
			else if(events[i].data.fd == listen_sd){ // an application is trying to connect
				if (debug) fprintf(stderr, "[epoll loop] - An application wants to connect\n");
				
				connected_sd = accept(listen_sd, NULL, NULL); // upper layer socket, either ping or routing, ID later
				if (connected_sd == -1){
					perror("accept");
					continue; 
				}
				u_ev.events = EPOLLIN|EPOLLHUP; 
				u_ev.data.fd = connected_sd; 
				if (epoll_ctl(epollfd, EPOLL_CTL_ADD, connected_sd, &u_ev) == -1){
					perror("epoll_ctl: unix_sock");
					close(connected_sd);
					continue; 
				}
			}
			else if (events[i].data.fd == local_ifs.ping_sock){
				struct ping_msg new_ping = {0}; 
				rc = recv(local_ifs.ping_sock, &new_ping, sizeof(new_ping.msg) + 1, 0);
				if (rc > 0) {
					/* if (!have_mac_address(new_ping.mip)) { // TODO should we ever use ARP again? 
						send_mip_arp_request(new_ping.mip, &local_ifs);
						continue; 
					}
					rc = send_ping_down(&local_ifs, &new_ping); */
					new_ping.ttl = (new_ping.ttl == 0) ? TTL: new_ping.ttl; 
					queue_tail_push(message_queue, &new_ping, new_ping.mip); // TODO dont think id matters, so just send destination mip
					send_routing_request(local_ifs.routing_sock, new_ping.mip); // TODO);
				}
				else if (rc == 0){ // ping application closed the connection 
					if (debug) printf("[epoll loop] - ping-application closed the connection. sd: %d\n", local_ifs.ping_sock);
					epoll_ctl(epollfd,  EPOLL_CTL_DEL, local_ifs.ping_sock, &u_ev);
					close(local_ifs.ping_sock);
					local_ifs.ping_sock = -1; // to prevent that new sockets are seen as the ping socket. 
				}
				else if (rc == -1){
					perror("recv");
				}
			}
			else if(events[i].data.fd == local_ifs.routing_sock){ 
				if (debug){printf("Getting data from routing daemon\n");}
				struct routing_msg msg = {0};
				rc = recv(local_ifs.routing_sock, &msg, sizeof(msg), MSG_PEEK);
				if (rc == 0){
					if (debug) puts("Routing socket hung up");
					epoll_ctl(epollfd, EPOLL_CTL_DEL, local_ifs.routing_sock, &u_ev); 
					close(local_ifs.routing_sock);
					local_ifs.routing_sock = -1; 
					continue; 
				}
				if (msg.padding == 0){ // if padding is not zero, its an update-message
				// handle that
					rc = recv(local_ifs.routing_sock, &msg, sizeof(msg), 0);
					
					// handle hello
					if(msg.type[2] == 'I'){
						send_hello_down(&local_ifs , msg); 
					}
					
					else if (msg.type[2] == 'P'){ // is a response
						// ttl = 255 means the node is unreachable, we should discard the ping_msg
						if(msg.ttl == 255) {
							queue_head_pop(message_queue); continue; 
						}
						struct ping_msg * ping = (struct ping_msg *)queue_head_pop(message_queue); 
						printf("Message from ping popped from queue: %s\n", ping->msg);
						send_ping_down(&local_ifs, ping, &msg);
					}
					
					continue; 
				}
				struct update_msg *update_msg = (struct update_msg*) calloc(1, htons(msg.padding) * 4);
				rc = recv(local_ifs.routing_sock, update_msg, msg.padding*4, 0);
				if(rc == -1){
					perror("recv");
					break; 
				}
				// printf("\n\n == Received update form routing ==\n == has %d entries\n\n", update_msg->length);
				rc = send_update_down(&local_ifs, update_msg);
				if(rc == -1){
					break; 
				}
				free(update_msg);

			}
			// check type and add it the appropiate place. 
			else if(events[i].data.fd == connected_sd){ 
				if (debug) printf("[epoll loop] - Getting some data from the non-identified connected socket\n");
				uint32_t identifier = {0};
				rc = recv(connected_sd, &identifier, sizeof(identifier), 0);
				if (rc == 0){
					if(debug) printf("[epoll loop] - connected node hung up\n");
					epoll_ctl(epollfd, EPOLL_CTL_DEL, connected_sd, NULL); 
					close(connected_sd);
					connected_sd = -1; 
					continue; 
				}
				printf("Got ID froom newly connected node: %d\n", ntohl(identifier)); 
				if (ntohl(identifier) == SDU_ROUTING) {
					local_ifs.routing_sock = connected_sd;
					struct routing_msg init = {local_mip, 0, "INI"/*T*/,0,0 }; 
					rc = write(local_ifs.routing_sock, &init, sizeof(struct routing_msg));
				}
				else if (ntohl(identifier) == SDU_PING) local_ifs.ping_sock = connected_sd; 
			}
		}
	}

	// clean up 
	close(raw_sock);
	close(listen_sd);
	unlink(unix_path);
}

int handle_e_packet(struct ifs_data *ifs ){
	struct sockaddr_ll so_name; 
	struct msghdr msg = {0};
	struct iovec msgvec[3]; // ether frame, mip header,  payload 
	struct ether_frame frame_hdr;
	struct mip_header mip_header;
	uint8_t payload[MAX_MSG_SIZE] = {0}; // assume update messages wont be bigger than max msg size - sizeof(ether frame + mip header)
	int rc; 
	
	msgvec[0].iov_base = &frame_hdr; 
	msgvec[0].iov_len = sizeof(struct ether_frame);
	msgvec[1].iov_base = &mip_header; 
	msgvec[1].iov_len = sizeof(struct mip_header);
	msgvec[2].iov_base = (uint8_t *)payload; 
	msgvec[2].iov_len = sizeof(payload); 
	
	msg.msg_name = &so_name; 
	msg.msg_namelen = sizeof(struct sockaddr_ll);
	msg.msg_iovlen = 3;
	msg.msg_iov = msgvec; 
	
	rc = recvmsg(ifs->rsock, &msg, 0); // TODO or switch to msg_peek flag if update is bigger
	if (rc <= 0){
		perror("recvmsg"); 
		return -1; 
	}
	
	if(debug){ 
		printf("\n[handle_e_packet] - received message from raw socket:\n**Ethernet addresses**\nSource address: "); 
		print_mac_addr(frame_hdr.src_addr, 6);
		printf("Destination address: "); print_mac_addr(frame_hdr.dst_addr, 6);
		printf("**MIP addresses** \nSource address: %d\nDestination address: %d\n", mip_header.src_addr, mip_header.dest_addr);
	}
	// adds the mip-mac mapping to the table if we don't have it already
	if (!have_mac_address(mip_header.src_addr)){ 
		struct mip_mac* ptr = mac_table;
		struct mip_mac new_entry; new_entry.mip = mip_header.src_addr;
		memcpy(new_entry.mac, frame_hdr.src_addr, 6); 
		new_entry.valid = true; 
		new_entry.ifindex = so_name.sll_ifindex; 
		ptr += mip_header.src_addr; 
		*ptr = new_entry;
	}
	if(mip_header.sdu_type == MIP_ARP){
		struct mip_arp *arp_hdr = (struct mip_arp*)payload;

		if (arp_hdr->type == ARP_REQUEST && arp_hdr->address == local_mip) {
			if (debug) printf("[handle_e_packet] - Received ARP request for mip-addres %d, sending response", local_mip);
			return send_mip_arp_response(ifs, &msg); 
		}
		if (arp_hdr->type == ARP_RESPONSE /* && arp_hdr->address == ping_mip */){
			if (debug) puts("[handle_e_packet] - Received ARP respons");
		}
	}
	else if(mip_header.sdu_type == SDU_PING){
		if (debug) puts("[handle_e_packet] - Received PING message");
		
		struct ping_msg *ping = (struct ping_msg*)payload;
		if (ping->mip == local_mip) {
			if(ifs->ping_sock < 3){ printf("ping_socket not initilized yet. Discards packet\n"); return 1; }
			rc = send_ping_up(ifs->ping_sock, ping, &mip_header); 
		}
		else {
			ping->ttl -= 1; 
			// if ttl is 0 after decrementing, discard package. 
			if (ping->ttl == 0) { 
				if (debug) printf("Discards ping from %d to %d with ttl 0\n", mip_header.src_addr, ping->mip);
				return 1;
			} //TODO return value?
			queue_tail_push(message_queue, ping, ping->mip);
			struct routing_msg request = {mip_header.src_addr, ping->ttl, "REQ", ping->mip, 0};
			fprintf(stderr, "Sending routing request for reaching %d with message:%s\nfrom %d", ping->mip, ping->msg, mip_header.src_addr);
			rc = write(ifs->routing_sock, &request, sizeof(struct routing_msg));
		}
		return rc; 
	}
	else if (mip_header.sdu_type == SDU_ROUTING){

		struct routing_msg * routing_msg = (struct routing_msg*)payload; // padding is 0 if its an hello, size if its an update.
		fprintf(stderr, "Routing_msg from: %d\t type: %c%c%c\n", routing_msg->sender_mip, routing_msg->type[0], routing_msg->type[1], routing_msg->type[2]);
		if(ifs->routing_sock < 3){ printf("routing sock not initialized yet, discards msg\n"); return 1; }
		if (routing_msg->type[2] == 'I'){ // hello-message 
			printf("[DEBUG] Writing HEI to routing_sock=%d\n", ifs->routing_sock); // TODO gpt
			fprintf(stderr, "[DEBUG] Writing to fd=%d\n", ifs->routing_sock);

			rc = write(ifs->routing_sock, routing_msg, sizeof(struct routing_msg));
			if(rc == -1) perror("write");
			return rc; // 
		}
		else if(routing_msg->type[2] == 'D') {// update-message
			int len = ntohs(routing_msg->padding); 
			struct update_msg * update = (struct update_msg*)payload; 

		
			rc = write(ifs->routing_sock, update, len*4);
			if(rc == -1) perror("write");
			return rc; 
		}
		
	}
	return 1; 
}
int send_mip_arp_response(struct ifs_data * ifs, struct msghdr * req_msg){
	if (debug) puts("\n[send_mip_arp_response] - Constructing mip-arp response");

	//info from received message
	struct ether_frame * request_eth = req_msg->msg_iov[1].iov_base; 
	struct mip_header * request_mip = req_msg->msg_iov[0].iov_base; 

	// set up for the message to be sent
	struct msghdr * msg = calloc(1, sizeof(struct msghdr));
	struct iovec msgvec[3]; //ether_frame, mip_header, mip_arp
	struct ether_frame eth_frame;
	struct mip_header mip_header;
	struct mip_arp arp_response = {0};

	// ethernet header
	memcpy(eth_frame.dst_addr, request_eth->src_addr, 6); 
	memcpy(eth_frame.src_addr, ifs->addr[0].sll_addr, 6); 
	eth_frame.eth_proto = htons(ETH_P_MIP);
	
	msgvec[0].iov_base = &eth_frame; msgvec[0].iov_len = sizeof(struct ether_frame);

	//mip_header
	mip_header.dest_addr = request_mip->src_addr; 
	mip_header.src_addr = local_mip;
	mip_header.ttl = 1; 
	mip_header.sdu_len = 1; 
	mip_header.sdu_type = MIP_ARP;
	
	msgvec[1].iov_base = &mip_header; msgvec[1].iov_len = sizeof(struct mip_header);

	//mip_arp_header
	arp_response.type = ARP_RESPONSE;
	arp_response.address = local_mip;
	
	msgvec[2].iov_base = &arp_response; msgvec[2].iov_len = sizeof(struct mip_arp);
	if(debug) printf("[send_mip_arp_response] -  Size of mip_arp message: %ld\n", sizeof(struct mip_arp));
	
	struct sockaddr_ll so_name = {0};
	so_name.sll_family = AF_PACKET; 
	so_name.sll_protocol = htons(ETH_P_MIP);
	so_name.sll_ifindex = mac_table[mip_header.dest_addr].ifindex; 
	memcpy(so_name.sll_addr, mac_table[mip_header.dest_addr].mac, 6);
	so_name.sll_halen    = 6;

	msg->msg_name = &so_name;
	msg->msg_namelen = sizeof(struct sockaddr_ll);
	msg->msg_iovlen = 3; 
	msg->msg_iov = msgvec;
	
	if(debug){
		printf("\n[send_mip_arp_response] - \nMAC address destination:"); print_mac_addr(eth_frame.dst_addr, 6);
	}
	//SEND! 
	int rc = sendmsg(ifs->rsock, msg, 0);
	if (rc == -1){
		perror("sendmsg");
		free(msg);
		return -1; 
	}
	if (debug) puts("[send_mip_arp_response] - arp_response sent");
	free(msg);
	return 1;
}

int send_mip_arp_request(int mip, struct ifs_data * ifs){
	if (debug) printf("We don't have the MAC-address for MIP:%d. Preparing MIP-ARP request\n", mip);
	struct ether_frame frame_hdr; 
	struct msghdr *msg = (struct msghdr *)calloc(1, sizeof(struct msghdr));
	struct iovec msgvec[3];

	// ethernet header
	uint8_t broadcast[6] = ETH_BROADCAST;
	memcpy(frame_hdr.dst_addr, broadcast, 6);
	memcpy(frame_hdr.src_addr, ifs->addr[0].sll_addr, 6);


	frame_hdr.eth_proto = htons(ETH_P_MIP); 
	msgvec[0].iov_base = &frame_hdr; 
	msgvec[0].iov_len= sizeof(struct ether_frame);

	// mip-header
	struct mip_header mip_header; 
	mip_header.dest_addr = mip; // TODO change here, used to be 255 which is obviously wrong 
	mip_header.src_addr = local_mip;
	mip_header.ttl = 1; // value for broadcast messages
	mip_header.sdu_len = 1; 
	mip_header.sdu_type = MIP_ARP;

	msgvec[1].iov_base = &mip_header;
	msgvec[1].iov_len = sizeof(struct mip_header);

	// en MIP-ARP request message
	struct mip_arp request = {0};
	request.type = ARP_REQUEST; 
	request.address = (unsigned char) mip; 
	
	msgvec[2].iov_base = &request;
	msgvec[2].iov_len = sizeof(struct mip_arp);


	struct sockaddr_ll so_name = {0};
	so_name.sll_family = AF_PACKET; 
	so_name.sll_protocol = htons(ETH_P_MIP);
	
	for (int i = 0; i < ifs->ifn; i++){
		so_name.sll_ifindex = ifs->addr[i].sll_ifindex; 
		memcpy(so_name.sll_addr, ifs->addr[i].sll_addr, 6);
		so_name.sll_halen    = 6;
		
		
		msg->msg_name = &so_name;
		msg->msg_namelen = sizeof(struct sockaddr_ll);
		msg->msg_iovlen = 3; 
		msg->msg_iov = msgvec;
	
		// send msg via raw socket 
		int rc = sendmsg(ifs->rsock, msg, 0);
		if (rc == -1){
			perror("sendmsg");
			free(msg);
			return -1; 
		}
		if (debug) printf("arp_request sent\n");
		free(msg);
	}
	return 1; 
}

// handle command line arguments
void handle_cl(int argc, char*argv[]){
	if ( argc < 3 || argc > 5 || (strcmp(argv[1], "-h") == 0) ){
		// print help, exit
		printf("%s", msg_usage);
		exit(EXIT_FAILURE);
	}
	if (argc == 4){
		char * option = argv[1]; 
		char * d = "-d";
		int rc = strcmp(option, d);
		if (rc == 0) { 
			// set debug options
			debug = true; 
		}
		else{ 
			printf("usage: mipd [-h] [-d] <socket_upper> <MIP address>\n");
			exit(EXIT_FAILURE); 
		}
		// TODO: do something with socket_upper to check for validity? 
		if( !(atoi(argv[argc - 1]) < 255)){ // check if MIP address is valid 
			printf("%s", msg_usage);
			exit(EXIT_FAILURE);
		}
	}
}
// from plenaries: 
void get_mac_from_interfaces(struct ifs_data *ifs)
{
	struct ifaddrs *ifaces, *ifp;
	int i = 0;

	/* Enumerate interfaces: */
	if (getifaddrs(&ifaces)) {
		perror("getifaddrs");
		exit(-1);
	}

	/* Walk the list looking for ifaces interesting to us */
	for (ifp = ifaces; ifp != NULL; ifp = ifp->ifa_next) {
		/* We make sure that the ifa_addr member is actually set: */
		if (ifp->ifa_addr != NULL &&
		    ifp->ifa_addr->sa_family == AF_PACKET &&
		    strcmp("lo", ifp->ifa_name))
		/* Copy the address info into the array of our struct */
		memcpy(&(ifs->addr[i++]),
		       (struct sockaddr_ll*)ifp->ifa_addr,
		       sizeof(struct sockaddr_ll));
	}
	/* After the for loop, the address info of all interfaces are stored */
	/* Update the counter of the interfaces */
	ifs->ifn = i;

	freeifaddrs(ifaces);
}

void print_mac_addr(uint8_t *addr, size_t len){

	size_t i;

	for (i = 0; i < len - 1; i++) {
		printf("%02x:", addr[i]);
	}
	printf("%02x\n", addr[i]);
}

bool have_mac_address(uint8_t mip){
	struct mip_mac *ptr = mac_table;
	ptr += mip; 
	if (ptr->valid == true){
		// if (debug) {fprintf(stderr, "We already have the MAC-address:"); print_mac_addr(ptr->mac, 6);}
		return true;	
	}
	return false;
}

int get_ifindex(struct ifs_data * ifs, int dest_mip){
	int i = 0; 
	for (; i < ifs->ifn; i++){
		if (ifs->addr[i].sll_ifindex == mac_table[dest_mip].ifindex) return i; 
	}
	return -1; 
}
int send_ping_up(int ping_sock, struct ping_msg*ping, struct mip_header *mip){ 
	ping->mip = mip->src_addr; // to make it easer to send it back correctly 
	
	if (debug) printf("[send_ping_up] - received a ping message: %s\n", ping->msg);
	int rc = write(ping_sock, ping, sizeof(*ping));
	if (rc == -1){
		perror("write");
		return - 1; 
	}
	if (debug) printf("rc for write: %d\n", rc);
	return 1; 
}

int send_ping_down(struct ifs_data * ifs, struct ping_msg *ping, struct routing_msg * routing_msg){
	
	if (debug) printf("[send_ping_down] - Sending ping-message.\nDestination: %d\nMessage: %s\n", ping->mip, ping->msg);

	//send ping message - set up
	struct msghdr *msg = (struct msghdr *)calloc(1, sizeof(struct msghdr));
	struct iovec msgvec[3]; // 0 - ether frame, 1 - mip_header, 2 - ping
	
	//prepare ethernet header
	struct ether_frame eth_frame; 

	memcpy(eth_frame.dst_addr, (mac_table + routing_msg->goal_mip)->mac, 6);
	int i = get_ifindex(ifs, routing_msg->goal_mip); 
	if( i == -1) return -1; 
	memcpy(eth_frame.src_addr, ifs->addr[i].sll_addr, 6); // TODO newest addition
	eth_frame.eth_proto = htons(ETH_P_MIP);

	msgvec[0].iov_base = &eth_frame; 
	msgvec[0].iov_len = sizeof(struct ether_frame);

	// mipheader
	struct mip_header mip_header = {0};
	mip_header.dest_addr = ping->mip; // receiver mip/next hop
	mip_header.src_addr = routing_msg->sender_mip; // original sender 
	mip_header.ttl = (routing_msg->ttl == 0) ? TTL : routing_msg->ttl; 
	mip_header.sdu_len = sizeof(struct ping_msg)/4;
	mip_header.sdu_type = SDU_PING; 

	msgvec[1].iov_base = &mip_header; 
	msgvec[1].iov_len = sizeof(struct mip_header);

	msgvec[2].iov_base = ping; 
	msgvec[2].iov_len = sizeof(*ping);

	struct sockaddr_ll so_name = {0};
	so_name.sll_family = AF_PACKET; 
	so_name.sll_protocol = htons(ETH_P_MIP);
	so_name.sll_ifindex = mac_table[routing_msg->goal_mip].ifindex; 
	memcpy(so_name.sll_addr, mac_table[routing_msg->goal_mip].mac, 6);
	so_name.sll_halen    = 6;

	msg->msg_name = &so_name; 
	msg->msg_namelen = sizeof(struct sockaddr_ll);
	msg->msg_iovlen = 3; 
	msg->msg_iov = msgvec;

	int rc = sendmsg(ifs->rsock, msg, 0);
	if (rc == -1){
		perror("sendmsg");
		free(msg);
		return -1; 
	}
	if (debug) printf("ping_msg sent to %d via %d with ttl %d\n", ping->mip, routing_msg->goal_mip, routing_msg->ttl);

	free(msg);

	return 1; 
} 

int send_routing_request(int routing_sock, uint8_t goal_mip){

	struct routing_msg req = {0}; 
	req.sender_mip = local_mip; // TODO no, should be original sender (fine if only used when i have gotten a ping from ping application 
	memcpy(&(req.type), "REQ", sizeof(char)*3);
	req.goal_mip = goal_mip; 

	int rc =  write(routing_sock, &req, sizeof(struct routing_msg));
	if (rc == -1) perror("write");
	return rc; 
}

int send_hello_down(struct ifs_data *ifs, struct routing_msg routing_msg){ // sends hello message over all available interfaces. 

	struct msghdr *msg = (struct msghdr * ) calloc(1, sizeof(struct msghdr));
	struct iovec msgvec[3];
	struct ether_frame ether_frame = {0}; 
	struct mip_header mip_header = {0}; 
	struct sockaddr_ll so_name = {0}; 

	// mip header
	mip_header.dest_addr = 255; 
	mip_header.src_addr = local_mip; 
	mip_header.ttl = 1; 
	mip_header.sdu_len = sizeof(struct routing_msg) / 4; 
	mip_header.sdu_type = SDU_ROUTING; 

	// msgvec
	msgvec[0].iov_base = &ether_frame; 
	msgvec[0].iov_len = sizeof(struct ether_frame);

	msgvec[1].iov_base = &mip_header; 
	msgvec[1].iov_len = sizeof(struct mip_header);
	
	msgvec[2].iov_base = &routing_msg; 
	msgvec[2].iov_len = sizeof(struct routing_msg);

	msg->msg_iovlen = 3; 
	msg->msg_iov = msgvec;

	// sockaddr_ll
	so_name.sll_family = AF_PACKET; 
	so_name.sll_protocol = htons(ETH_P_MIP);
	msg->msg_name = &so_name;
	msg->msg_namelen = sizeof(struct sockaddr_ll);
	msg->msg_iovlen = 3; 
	msg->msg_iov = msgvec;

	// ether dest
	uint8_t broadcast[6] = ETH_BROADCAST; 
	memcpy(ether_frame.dst_addr, broadcast, 6);
	ether_frame.eth_proto = htons(ETH_P_MIP); 

	// Fill ether_frame with info for each interface, send message over each interface. 
	for (int i = 0; i < ifs->ifn; i++){
		// eth_frame 
		memcpy(ether_frame.src_addr, ifs->addr[i].sll_addr, 6);
		// sockaddr_ll
		so_name.sll_ifindex = ifs->addr[i].sll_ifindex; 
		memcpy(so_name.sll_addr, ifs->addr[i].sll_addr, 6);
		so_name.sll_halen = 6; 
		// send
		int rc = sendmsg(ifs->rsock, msg, 0);
		if (rc == -1){
			perror("sendmsg");
			if (debug) fprintf(stderr, "Error with sending hello to ifindex: %d", ifs->addr[i].sll_ifindex);
		}
	}
	free(msg);
	return 1; 
}

int send_update_down(struct ifs_data *ifs, struct update_msg *update){

	struct msghdr *msg = calloc(1, sizeof(struct msghdr));
	struct iovec msgvec[3]; 
	struct ether_frame ether_frame = {0}; 
	struct mip_header mip_header = {0}; 
	struct sockaddr_ll so_name = {0}; 
	
	// populate stupid header, double check size and stuff
	populate_msg(msg, msgvec, &ether_frame, &mip_header, &so_name, ifs, SDU_ROUTING, 1, update->hdr.goal_mip);
	
	mip_header.sdu_len = update->hdr.padding; // should already be network byte order

	msgvec[2].iov_base = update;
	msgvec[2].iov_len = UPDATE_MSG_SIZE(update->length);

	int rc = sendmsg(ifs->rsock, msg, 0);
	if (rc == -1){
		perror("sendmsg");
	}
	else{
		if (debug) printf("Sent update_msg to %d with %d entries\n", update->hdr.goal_mip, update->length);
	}
	free(msg);

	return rc; 
}


int populate_msg(struct msghdr * msg, struct iovec * msgvec, struct ether_frame * ether_frame, struct mip_header * mip_header, struct sockaddr_ll * so_name , struct ifs_data * ifs,  int type, int ttl, uint8_t dest_mip){
	
	struct mip_mac mip_mac = mac_table[dest_mip];
	memcpy(ether_frame->dst_addr, mip_mac.mac, 6);

	// find correct address for us
	int i = 0; 
	for (; i < ifs->ifn; i++){
		if (ifs->addr[i].sll_ifindex == mac_table[dest_mip].ifindex) break; 
	}
	memcpy(ether_frame->src_addr, (ifs->addr[i]).sll_addr, 6); 
	
	
	msg->msg_iov = msgvec;
	msg->msg_iovlen = 3;

	ether_frame->eth_proto = htons(ETH_P_MIP); 
	msgvec[0].iov_base = ether_frame; 
	msgvec[0].iov_len= sizeof(struct ether_frame);
	mip_header->dest_addr = dest_mip; 
	mip_header->src_addr = local_mip;
	mip_header->ttl = ttl; 
	// mip_header->sdu_len not set here.  
	mip_header->sdu_type = type;

	msgvec[1].iov_base = mip_header; 
	msgvec[1].iov_len = sizeof(struct mip_header);

	
	so_name->sll_family = AF_PACKET; 
	so_name->sll_protocol = htons(ETH_P_MIP);
	so_name->sll_ifindex = mac_table[dest_mip].ifindex; 
	memcpy(so_name->sll_addr, mac_table[dest_mip].mac, 6);
	so_name->sll_halen    = 6;

	msg->msg_name = so_name;
	msg->msg_namelen = sizeof(struct sockaddr_ll);


	return 1; 
}
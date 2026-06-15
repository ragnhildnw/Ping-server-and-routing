# include "ping.h"

static char * usage = "\n\nusage: ping_client [-h] <socket_lower> <message> <destination_host> <TTL>\nsocket_lower: path to unix socket\nmessage: your message to be sent to the ping server\ndestination_host: the MIP address of the destination host. Valid address range: 0-254\nTTL: time to live - max number of hops for this message\n";

int main(int argc, char *argv[]){
    // command line arguments
	if(argc < 5 || 
        (strcmp(argv[1], "-h") == 0) || 
        (atoi(argv[argc -1]) > 254) || atoi(argv[argc - 2]) < 0 || atoi(argv[argc-1]) > 15) 
    {
		printf("%s", usage);
        exit(EXIT_FAILURE);
	}
    char * path = argv[1]; 
    
    struct ping_msg ping = {0};
    int len = strlen(argv[argc-3]);
    strncpy(ping.msg, argv[argc - 3], len);
    ping.mip = atoi(argv[argc - 2]); 
    ping.ttl = atoi(argv[argc-1]);

    fprintf(stderr, "message to be sent: %s\nmip destination: %d\n", ping.msg, ping.mip);
    
    // set up 
    int sock_d, epollfd, rc; 
    struct epoll_event ev, events[MAX_APP_EVENTS];

    struct sockaddr_un addr; 
    memset(&addr, 0, sizeof(struct sockaddr_un));
    
    // create and connect unix socket
    sock_d = socket(AF_UNIX, SOCK_SEQPACKET, 0); 
    if (sock_d == -1){
        int errn = errno; 
        fprintf(stderr, "errno: %d\n", errn);
        perror("socket");
        exit(EXIT_FAILURE);
    }

    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, path, sizeof(addr.sun_path) - 1);

    epollfd = epoll_create1(0);
    if (epollfd == -1){
        perror("epoll_creat1");
        close(sock_d);
        exit(EXIT_FAILURE);
    }
    ev.events = EPOLLIN; 
    ev.data.fd = sock_d; 
    if (epoll_ctl(epollfd, EPOLL_CTL_ADD, sock_d, &ev) == -1){
        perror("epoll_ctl");
        close(sock_d);
        exit(EXIT_FAILURE);
    }

    rc = connect(sock_d, (struct sockaddr *)&addr, sizeof(addr));
    if ( rc < 0) {
        perror("connect");
        close(sock_d);
        exit(EXIT_FAILURE);
	}
    // identify as PING
    uint32_t type = htonl(SDU_PING);
    rc = write(sock_d, &type, 4);
    if (rc == -1){
        perror("write");
        close(sock_d);
        exit(EXIT_FAILURE);
    }

    // send message
    rc = write(sock_d, &ping, sizeof(ping));
    if (rc == -1){
        perror("write");
        close(sock_d);
        exit(EXIT_FAILURE);
    }
    
    clock_t t1 = clock(); 
    /*
    wait for maximum 1 second before exiting. 
    receive message. print time from PING sent to PONG received.
    exit. 
    */
    struct ping_msg recv_ping = {0};
    while(true){
        puts("[ping_server] - in epoll_loop");
        rc = epoll_wait(epollfd, events, MAX_APP_EVENTS, 1000);
        if (rc == 0){
            close(sock_d);
            puts("ping_client timed out. \n\n**GOOD BYE**\n\n");
            exit(EXIT_FAILURE);
        }
        else if(rc == -1){
            perror("epoll_wait");
            close(sock_d);
            exit(EXIT_FAILURE);
        }
        fprintf(stderr, "Getting som data\n");
        if (events->data.fd == sock_d){
            rc = recv(sock_d, &recv_ping, sizeof(ping), 0);
            if (rc < 1){
                perror("recv");
                break; 
            }
            clock_t t2 = clock();
            double total = (double) (t2 - t1)/ CLOCKS_PER_SEC; 
            printf("Got a message: \nPONG:%s\n", recv_ping.msg);
            printf("RTT: %f\n", total);
            close(sock_d);
            puts("Quitting program.\n\n**GOOD BYE**\n\n");
            break; 
        }
    }

}
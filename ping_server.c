# include "ping.h"

static char * usage = "\n\nusage: ping_server [-h] <socket_lower>\nsocket lower: path to unix socket\n\n";

int main(int argc, char *argv[]){
    // command arguments
	if(argc != 2 || (strcmp(argv[1], "-h") == 0)) {
		printf("%s", usage);
        exit(EXIT_FAILURE);
	}
    char * path = argv[1]; 
    int sock_d, epollfd, rc; 
    struct epoll_event ev, events[MAX_APP_EVENTS];

    struct sockaddr_un addr; 
    memset(&addr, 0, sizeof(struct sockaddr_un));
    
    // fix sockets
    sock_d = socket(AF_UNIX, SOCK_SEQPACKET, 0);
    if (sock_d == -1){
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
    rc = write(sock_d, &type, sizeof(uint32_t));
    if (rc == -1){
        perror("write");
        close(sock_d);
        exit(EXIT_FAILURE);
    }

    struct ping_msg ping = {0};    
    while (true) {
        puts("[ping_server] - in epoll loop");
        rc = epoll_wait(epollfd, events, MAX_APP_EVENTS, -1);
        if (rc == -1){
            perror("epoll_wait");
            break; 
        }
        if (events->data.fd == sock_d){
            //receive message
            rc = recv(sock_d, &ping, sizeof(struct ping_msg), 0);
            if (rc < 1){
                perror("recv");
                break; 
            }
            fprintf(stderr, "[ping_server] - received message: \nPING:%s\n", ping.msg);
            ping.ttl = 0; 
            rc = write(sock_d, &ping, sizeof(ping)); 
            if (rc == -1){
                perror("send");
            }
            ping = (struct ping_msg){0};
            // break; // exit program after first receiving and then sending one (1) message. 
        }
    }
    close(sock_d);
}


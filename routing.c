// routing
#include "routing.h"


static char* usage = "\n\nusage: routingd [-h] [-d] <path_to_lower_socket>\n\n\n";
static bool debug = false; 
static uint8_t local_mip; 

static Neighbour * neighbours;
static int known_neighbours_count = 0; 
static int max_neighbours = 10; 

static int known_nodes_count = 0; 
static struct next_hop route[255] = {0}; // array for all possible hops. index is the mip-address of the goal node

int main(int argc, char *argv[]){

    // assume command line argument: program [-h] [-d] <path_to_socket>
    if (argc < 2 || !strcmp(argv[1], "-h") || argc > 4){
        printf("%s", usage);
        exit(EXIT_FAILURE);
    }
    debug = !strcmp(argv[argc-2], "-d") ? true: false; 

    Neighbour * init_neighbours = (Neighbour *)calloc(max_neighbours, sizeof(Neighbour)); 
    neighbours = init_neighbours; 
    char * path = argv[argc - 1]; 
    int sock_d, epollfd, rc; 
    struct epoll_event ev, events[MAX_R_EVENTS]; 
    
    struct sockaddr_un addr = {0}; 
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
    // Connect
    rc = connect(sock_d, (struct sockaddr *)&addr, sizeof(addr));
    if ( rc < 0) {
		perror("connect");
		close(sock_d);
		exit(EXIT_FAILURE);
	}
    // send ID
    uint32_t type = htonl(SDU_ROUTING);
    rc = write(sock_d, &type, 4); 
    if(rc == -1){
        perror("write");
        close(sock_d);
        exit(EXIT_FAILURE);
    }
    
    time_t last_hello = 0; 
    time_t last_timeout_check = 0;
    time_t last_update = 0;  
    time_t current_time;
    // send HELLO-messages every x seconds
    while(true){ 
        bool seen_change = false; // tells us when we need to update the routing table
        int ready = epoll_wait(epollfd, events, 10, 0); 
        if(ready > 0){ // i will never be > 1
            struct routing_msg msg = {0}; 
            // peeking to check the message-type (either routing_msg or update_msg)
            rc = recv(sock_d, &msg, sizeof(struct routing_msg), MSG_PEEK);
            if(rc < 1){
                perror("recv");
                break; 
            } 
            
            // its a hello or request message
            if (msg.padding == 0){ 
                rc = recv(sock_d, &msg, sizeof(struct routing_msg), 0);
                if (msg.type[0] == 'I') local_mip = msg.sender_mip;
                else if (msg.type[2] == 'I'){
                    current_time = time(NULL);
                    seen_change = (register_hello(msg.sender_mip, current_time) == 2) ? true : false;
                }
                else if (msg.type[2] == 'Q'){
                    if (debug) printf("\n\n\nRouting request for reaching %d\n", msg.goal_mip);
                    uint8_t next_hop = find_next_hop(msg.goal_mip); 
                    if(debug)printf("Next hop is %d\n\n\n", next_hop);
                    rc = send_response(sock_d, msg, next_hop);
                    if (rc < sizeof(struct routing_msg)){
                        perror("write");
                        fprintf(stderr, "Error with sending response message");
                    }
                }
            }
            // padding used for size of message if its an update
            else{ 
                int size = ntohs(msg.padding)*4;
                struct update_msg * update = calloc(1, size); 
                rc = recv(sock_d, update, size, 0);
                if (rc < 0){
                    perror("recv"); 
                    break; 
                }
                int res = update_routing(update);
                seen_change = res ? true : seen_change;  
                // printf("\n=== Received update ===\n\n");
                free(update);
            }
        }
        current_time = time(NULL); 
        if (current_time - last_hello >= HELLO_INTERVAL){
            rc = send_hello(sock_d);
            if (rc == -1){
                perror("write");
                free(neighbours);
                close(sock_d);
                exit(EXIT_FAILURE);
            }
            else last_hello = time(NULL);
        }
        if (current_time - last_timeout_check >= TIMEOUT_INTERVAL){ 
            // if(debug) puts("Timeout check");

            int timed_out = timeout_check(current_time); 
            if (debug && timed_out != 0) printf("Timeout count: %d\n", timed_out);

            if (timed_out) seen_change = true; 
            print_neighbours();
            last_timeout_check = time(NULL); 
        }
        // send out routing-updates if there has been changes to the routing table, or the timer has gone AND we have more than one known node. 
        if (seen_change || (current_time - last_update >= UPDATE_INTERVAL)){
            if(known_neighbours_count < 1 ) continue; 
            struct update_msg * update = malloc(UPDATE_MSG_SIZE(known_nodes_count));
            if(!update){perror("calloc"); exit(EXIT_FAILURE);}
            
            // iterate over our neighbours and make an update-message for each one
            for (int i = 0; i < known_neighbours_count; i++){
                if(!((neighbours + i)->state == CONNECTED)) continue; 
                
                // reset the struct
                memset(update, 0, UPDATE_MSG_SIZE(known_nodes_count)); 

                uint8_t neighbour = (neighbours + i)->address;
                
                // function call to fill struct
                make_periodic_update(neighbour, update); 
                if(update->length < 1) continue; 

                write(sock_d, update, UPDATE_MSG_SIZE(update->length)); 
                if (debug) printf("Send update to %d with %d entries\n", neighbour, update->length);
            }

            free(update); 
            last_update = time(NULL);
            print_routing_table();
        }
    }

    /* clean up*/
    free(neighbours);
    close(sock_d);
}

int send_response(int socket, struct routing_msg request, uint8_t next_hop){
    uint8_t ttl = (next_hop == 255) ? 255: request.ttl; 
    struct routing_msg response = {request.sender_mip, ttl,  "RSP", next_hop, 0};
    int rc = write(socket, &response, sizeof(struct routing_msg));
    return rc; 
}

int register_hello(uint8_t mip, time_t time){
    int returnvalue = 1; 
    // if(debug) printf("Got hello from: %d\n", mip);
    // if the hello is from a new neighbour, add it to the neighbours list and the routing table
    if(!have_neighbour(mip)){
        if(debug) printf("Hello from new neighbour - adding to neighbour and route-table\n");
        // if(debug) printf("Got hello from new neighbour with addres %d\n", mip);
        Neighbour * new = (neighbours + known_neighbours_count++);
        new->address = mip; new->last_hello = time; new->state = CONNECTED; 

        // Add the info about the new neighbour in the routing table
        struct next_hop * new_hop = (route + mip); 
        new_hop->goal_node = mip; new_hop->cost = 1; new_hop->first_hop = mip; new_hop->valid = 1; 

        known_nodes_count++; 
        
        // if the list is full, allocate twice the memory
        if (known_neighbours_count > max_neighbours){ 
            Neighbour * new_list = (Neighbour *)calloc(max_neighbours *2, sizeof(Neighbour));
            if(!new_list){ perror("calloc"); exit(EXIT_FAILURE);}
            memcpy(new_list, neighbours, sizeof(Neighbour) * max_neighbours);
            max_neighbours *= 2; 
            free(neighbours);
            neighbours = new_list; 
            if(debug) printf("Neighbour-list full, doubled max-neighbours to: %d\n", max_neighbours);
        }
        return 2;
    }
    // if its a known neighbour, update the field last_hello 
    else{
        for (int i = 0 ; i < known_neighbours_count; i++){
            if ((neighbours + i)->address == mip) {
                (neighbours + i)->last_hello = time; 
                if ((neighbours + i)->state == DISCONNECTED){
                    (neighbours + i)->state = CONNECTED;
                    
                    route[(neighbours + i)->address].cost = 1; 
                    returnvalue = 2; 
                }
            }
        }
    }

    return returnvalue; 
}

int timeout_check(time_t current_time){
    int count = 0; 
    for (int i = 0; i < known_neighbours_count; i++){
        Neighbour * neighbour = (neighbours + i);
        if (neighbour->last_hello < (current_time - TIMEOUT_INTERVAL)){
            neighbour->state = DISCONNECTED;
            count++; 
            route[neighbour->address].cost = 255; 
        }
    }
    return count; 
}
char * get_state(node_state_t state){
    switch(state){
        case INIT: return "INIT"; 
        case CONNECTED: return "CONNECTED";
        case DISCONNECTED: return "DISCONNECTED";
    }
    return ""; 
}

bool update_routing(struct update_msg * update){
    uint8_t sender_mip = update->hdr.sender_mip;
    if(!have_neighbour(sender_mip)) register_hello(sender_mip, time(NULL));
    int cost_to_sender = route[sender_mip].cost; 
    // iterate over array from sender
    // check each entry: do i have it, if so, is this a shorter path?
    bool changed = false; 
    for (int i = 0; i < update->length; i++){ 
        uint8_t goal = update->array[i].mip_addr;
        if(!route[goal].valid){ // we don't have the mip in routing table, adding it as is. 
            route[goal].goal_node = goal; 
            route[goal].first_hop = sender_mip; 
            route[goal].cost = cost_to_sender + update->array[i].cost;
            route[goal].valid = 1; 
            changed = true; 
            printf("\t==Got a new entry: reach %d through %d with cost %d==\n", goal, sender_mip, route[goal].cost);
        }
        else if ( update->array[i].cost + cost_to_sender < route[goal].cost ) { // update gave us cheaper path
            route[goal].first_hop = sender_mip; 
            route[goal].cost = update->array[i].cost + cost_to_sender; 
            route[goal].valid = 1; 
            changed = true; 
            printf("\t==Got a cheaper path for %d through %d with cost %d==\n", goal, sender_mip, route[goal].cost);
        }
        if(update->array[i].cost == 255){
        // only updates if we reach the goal mip through the sender
            if(route[goal].first_hop == sender_mip) {
                route[goal].cost = 255; 
                changed = true; 
            }
        }
    }
    return changed; 
}

void make_periodic_update(uint8_t neighbour, struct update_msg * update){
    update->length = 0; 
    // iterate over all mip-addresses and add the relevant ones to the array
    for (int i = 0; i < 255; i++){
        //If there is a valid entry there that is not the neighbour we are sending this update to, add it to the update array. 
        if(!route[i].valid) continue; 
        if (route[i].goal_node == neighbour) continue; 
        // update the routing table: 
        if(route[route[i].first_hop].cost == 255) route[i].cost = 255; 
        if(route[i].cost == 255){ if (route[route[i].first_hop].valid && route[route[i].first_hop].cost < 255) route[i].cost = route[route[i].first_hop].cost + 1;} 
        update->array[update->length].mip_addr = route[i].goal_node; 
        // poison reverse: if the next hop is our neighbour, set the cost to 255 
        update->array[update->length].cost = (route[i].first_hop == neighbour) ? 255 : route[i].cost; 
        
        update->length++; 
    }
    update->hdr.sender_mip = local_mip; 
    update->hdr.goal_mip = neighbour; 
    memcpy(update->hdr.type, "UPD", 3);
    update->hdr.ttl = 1; 
    update->hdr.padding = htons((UPDATE_MSG_SIZE(update->length) + 3 ) /4); 
}

void print_neighbours(){ 
    if (known_neighbours_count > 0) printf("========= Neighbours ========\n");
    for (int i = 0; i < known_neighbours_count; i++){
        printf("INDEX: %d ||\tAddress: %d \t||\tState: %s\n",i,  (neighbours + i)->address, get_state((neighbours + i)->state)); 
    }
}

void print_routing_table(){
    printf("======== Routing Table ========\n");
    printf("GOAL \t FIRST HOP \t COST\n");
    for (int i = 0; i < 255; i++){
        if(!route[i].valid) continue; 
        printf("%d\t    %d\t\t%d\n", route[i].goal_node, route[i].first_hop, route[i].cost);
    }
}

uint8_t find_next_hop(uint8_t mip){
    uint8_t next_hop = (route[mip].valid == 0) ? 255 : route[mip].first_hop; 
    if (next_hop == 255) return next_hop; 
    for (int i = 0; i < known_neighbours_count; i++){
        if((neighbours + i)->address == next_hop){
            if((neighbours + i)->state == DISCONNECTED) return 255; 
            return next_hop; 
        }
    }
    return 255; 
}
bool have_neighbour(uint8_t mip){
    Neighbour * ptr = neighbours; 
    for (int i = 0; i < known_neighbours_count; i++){
        if((ptr + i)->address == mip) return true; 
    }
    return false; 
}

int send_hello(int sock){
    struct routing_msg msg = {0};
    msg.sender_mip = local_mip; 
    msg.ttl = 1; // because its a broadcast msg
    msg.type[0] = 'H';
    msg.type[1] = 'E';
    msg.type[2] = 'I';
    msg.goal_mip = 255; 
    puts("Sends hello");
    return write(sock, &msg, sizeof(msg));
}

CC=gcc
CFLAGS= -g -Wall
#DEPS= mip.h ping.h

all: pings routingd mipd

mipd: mipd.c mip.h queue.c queue.h
	gcc $(CFLAGS) mipd.c queue.c -o mipd

pings: ping_server.c ping_client.c ping.h
	gcc $(CFLAGS) ping_server.c -o ping_server
	gcc $(CFLAGS) ping_client.c -o ping_client

routingd: routing.c routing.h
	gcc $(CFLAGS) routing.c -o routingd

clean: 
	rm -f mipd ping_server ping_client usockA usockB usockC usockD usockE routingd
/* SPDX-License-Identifier: GPL-2.0-only */
/* Harmless positive controls: loopback datagram attempts must be blocked
 * by the lab interposer before libc sends them. No external destination. */
#include <assert.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <sys/socket.h>
#include <unistd.h>
int main(void)
{
    int v4=socket(AF_INET,SOCK_DGRAM,0);
    int v6=socket(AF_INET6,SOCK_DGRAM,0);
    assert(v4>=0 && v6>=0);
    struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(9),
        .sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    struct sockaddr_in6 b={.sin6_family=AF_INET6,.sin6_port=htons(9),
        .sin6_addr=IN6ADDR_LOOPBACK_INIT};
    char byte='x';
    struct iovec v={.iov_base=&byte,.iov_len=1};
    struct msghdr m={.msg_name=&a,.msg_namelen=sizeof(a),.msg_iov=&v,.msg_iovlen=1};
    errno=0;
    assert(sendmsg(v4,&m,0)==-1 && errno==EPERM);
    errno=0;
    assert(sendto(v6,&byte,1,0,(struct sockaddr *)&b,sizeof(b))==-1 && errno==EPERM);
    close(v4);close(v6);
    puts("NETWORK CONTROL OK");
    return 0;
}

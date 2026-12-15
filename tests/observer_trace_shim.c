/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only interposer; never linked or installed with usteerd. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libubus.h>
#include <sys/stat.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#define REAL(name) __typeof__(&name) real = dlsym(RTLD_NEXT,#name); if (!real) _exit(91)
#define TRACE(...) do { fprintf(stderr,"TRACE "); fprintf(stderr,__VA_ARGS__); fputc('\n',stderr); fflush(stderr); } while(0)
struct ubus_context *ubus_connect(const char *path)
{
    const char *expected=getenv("OBSERVER_TRACE_SOCKET");
    struct stat st;
    if (!expected || expected[0]!='/' || (path && strcmp(path,expected)) ||
        lstat(expected,&st) || !S_ISSOCK(st.st_mode)) _exit(92);
    REAL(ubus_connect);
    TRACE("connect private");
    return real(expected);
}
int ubus_lookup(struct ubus_context *ctx,const char *path,ubus_lookup_handler_t cb,void *priv)
{
    REAL(ubus_lookup); TRACE("lookup %s",path?path:"<all>"); return real(ctx,path,cb,priv);
}
int ubus_register_event_handler(struct ubus_context *ctx,struct ubus_event_handler *ev,const char *pattern)
{
    REAL(ubus_register_event_handler); TRACE("event-handler %s",pattern?pattern:"<all>"); return real(ctx,ev,pattern);
}
int ubus_register_subscriber(struct ubus_context *ctx,struct ubus_subscriber *obj)
{
    REAL(ubus_register_subscriber); TRACE("register-subscriber"); return real(ctx,obj);
}
int ubus_subscribe(struct ubus_context *ctx,struct ubus_subscriber *obj,uint32_t id)
{
    REAL(ubus_subscribe); TRACE("subscribe %u",id); return real(ctx,obj,id);
}
int ubus_unsubscribe(struct ubus_context *ctx,struct ubus_subscriber *obj,uint32_t id)
{
    REAL(ubus_unsubscribe); TRACE("unsubscribe %u",id); return real(ctx,obj,id);
}
int ubus_send_event(struct ubus_context *ctx,const char *id,struct blob_attr *msg)
{
    REAL(ubus_send_event); TRACE("send-event %s",id); return real(ctx,id,msg);
}
int ubus_invoke_fd(struct ubus_context *ctx,uint32_t obj,const char *method,
    struct blob_attr *msg,ubus_data_handler_t cb,void *priv,int timeout,int fd)
{
    REAL(ubus_invoke_fd); TRACE("invoke %u %s",obj,method); return real(ctx,obj,method,msg,cb,priv,timeout,fd);
}
int ubus_invoke_async_fd(struct ubus_context *ctx,uint32_t obj,const char *method,
    struct blob_attr *msg,struct ubus_request *req,int fd)
{
    REAL(ubus_invoke_async_fd); TRACE("async %u %s",obj,method); return real(ctx,obj,method,msg,req,fd);
}

/* Remote transport in pinned r24 uses sendmsg (IPv4) and sendto (IPv6).
 * Preserve AF_UNIX traffic, fail closed before any IP datagram can leave
 * this isolated test process. Trace attempts, not successful sends.
 * No claim about arbitrary direct syscalls or other unwrapped APIs. */
static bool ip_attempt(int fd,const struct sockaddr *addr,socklen_t len)
{
    struct sockaddr_storage local;
    socklen_t size=sizeof(local);
    int saved=errno;
    bool ip=addr && len>=sizeof(addr->sa_family) &&
        (addr->sa_family==AF_INET || addr->sa_family==AF_INET6);
    if (!ip && !getsockname(fd,(struct sockaddr *)&local,&size))
        ip=local.ss_family==AF_INET || local.ss_family==AF_INET6;
    errno=saved;
    return ip;
}
ssize_t sendmsg(int fd,const struct msghdr *msg,int flags)
{
    REAL(sendmsg);
    if (ip_attempt(fd,msg?msg->msg_name:NULL,msg?msg->msg_namelen:0)) {
        TRACE("IP-SEND sendmsg"); errno=EPERM; return -1;
    }
    return real(fd,msg,flags);
}
ssize_t sendto(int fd,const void *buf,size_t len,int flags,const struct sockaddr *addr,socklen_t size)
{
    REAL(sendto);
    if (ip_attempt(fd,addr,size)) {
        TRACE("IP-SEND sendto"); errno=EPERM; return -1;
    }
    return real(fd,buf,len,flags,addr,size);
}

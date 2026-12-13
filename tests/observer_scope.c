/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/scope.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    struct obs_scope_config s={0};
    char text[]="hostapd.b,hostapd.a";
    assert(obs_scope_parse(&s,text));
    memset(text,'x',sizeof(text));
    assert(s.count==2 && !strcmp(s.names[0],"hostapd.b") && !strcmp(s.names[1],"hostapd.a"));
    assert(!obs_scope_parse(&s,"hostapd.a") && s.blocked && !s.count);
    const char *bad[]={"","hostapd.","hostapd.a,","hostapd.a,,hostapd.b","hostapd.a,hostapd.a",
        "hostapd.*","hostapd.a b","network.wireless","hostapd.a/1","hostapd.a\n"};
    for(unsigned int i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        memset(&s,0,sizeof(s)); assert(!obs_scope_parse(&s,bad[i]) && s.blocked && !s.count);
    }
    char cap[1200]={0};
    for(unsigned int i=0;i<16;++i) {char name[32]; snprintf(name,sizeof(name),"%shostapd.%u",i?",":"",i); strcat(cap,name);}
    memset(&s,0,sizeof(s)); assert(obs_scope_parse(&s,cap) && s.count==16);
    strcat(cap,",hostapd.16"); memset(&s,0,sizeof(s)); assert(!obs_scope_parse(&s,cap));
    memset(cap,'a',sizeof(cap)-1); cap[sizeof(cap)-1]=0;
    memset(&s,0,sizeof(s)); assert(!obs_scope_parse(&s,cap));
    puts("PASS explicit scope owned copy, strict grammar, duplicate/empty/overflow and one-shot refusal");
    memset(&s,0,sizeof(s)); assert(obs_scope_parse(&s,"hostapd.b,hostapd.a"));
    struct obs_discovery d={0};
    assert(obs_discovery_begin(&d,71,3,100,true));
    assert(obs_discovery_note(&d,10) && obs_discovery_bind(&d,10,1));
    assert(obs_discovery_note(&d,11) && obs_discovery_bind(&d,11,2));
    assert(obs_discovery_finish(&d,71,3,110,true,2));
    struct obs_scope_seen seen[]={{"hostapd.a",1,10,true,true},{"hostapd.b",2,11,true,true}};
    struct obs_scope_mapping m={0};
    assert(obs_scope_bind(&m,&s,&d,seen,2,71,3,4,110));
    assert(m.members[0].ap==2 && m.members[1].ap==1);
    assert(obs_scope_current(&m,&d,71,3,4,5099));
    assert(!obs_scope_current(&m,&d,71,3,4,5100));
    assert(!obs_scope_current(&m,&d,71,3,5,110));
    assert(!obs_scope_current(&m,&d,71,4,4,110));
    assert(!obs_scope_bind(&m,&s,&d,seen,2,71,3,4,110) && m.blocked);
    puts("PASS explicit scope exact original mapping, canonical order, expiry/config/gap and no rebinding");
    for(unsigned int i=0;i<4;++i) {
        memset(&m,0,sizeof(m));
        struct obs_scope_seen x[2]; memcpy(x,seen,sizeof(x));
        if(i==0) x[1].enabled=false;
        if(i==1) x[1].subscribed=false;
        if(i==2) x[1].peer=99;
        if(i==3) x[1].name="hostapd.extra";
        assert(!obs_scope_bind(&m,&s,&d,x,2,71,3,4,110) && m.blocked && !m.count);
    }
    memset(&m,0,sizeof(m)); assert(!obs_scope_bind(&m,&s,&d,seen,1,71,3,4,110));
    memset(&m,0,sizeof(m)); assert(obs_scope_bind(&m,&s,&d,seen,2,71,3,4,110));
    obs_discovery_invalidate(&d); assert(!obs_scope_current(&m,&d,71,3,4,110));
    obs_scope_revoke(&m); assert(m.blocked && !m.bound);
    printf("PASS scope missing/extra/disabled/unsubscribed/replaced and revocation; bytes=%zu\n",sizeof(s)+sizeof(m));
    return 0;
}

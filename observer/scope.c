/* SPDX-License-Identifier: GPL-2.0-only */
#include "scope.h"
#include <string.h>
typedef char scope_budget_check[sizeof(struct obs_scope_config)+sizeof(struct obs_scope_mapping)<=2048?1:-1];
static bool character(unsigned char c)
{
    return (c>='a'&&c<='z') || (c>='A'&&c<='Z') ||
        (c>='0'&&c<='9') || c=='_' || c=='-' || c=='.';
}
bool obs_scope_parse(struct obs_scope_config *s,const char *text)
{
    if(!s) return false;
    if(s->configured || s->blocked || !text) goto bad;
    size_t total=strnlen(text,OBS_SCOPE_TEXT_MAX+1u);
    if(!total || total>OBS_SCOPE_TEXT_MAX) goto bad;
    size_t start=0;
    for(size_t i=0;i<=total;++i) {
        if(i<total && text[i]!=',') {
            if(!character((unsigned char)text[i])) goto bad;
            continue;
        }
        size_t len=i-start;
        if(len<=8 || len>OBS_SCOPE_NAME_MAX || s->count>=OBS_LIFE_AP_MAX ||
            memcmp(text+start,"hostapd.",8)) goto bad;
        for(unsigned int j=0;j<s->count;++j)
            if(strlen(s->names[j])==len && !memcmp(s->names[j],text+start,len)) goto bad;
        memcpy(s->names[s->count],text+start,len);
        s->names[s->count++][len]=0;
        start=i+1;
    }
    s->configured=true;
    return true;
bad:
    memset(s,0,sizeof(*s));
    s->blocked=true;
    return false;
}
void obs_scope_revoke(struct obs_scope_mapping *m)
{
    if(!m) return;
    memset(m,0,sizeof(*m)); m->blocked=true;
}
bool obs_scope_bind(struct obs_scope_mapping *m,const struct obs_scope_config *s,
    const struct obs_discovery *d,const struct obs_scope_seen *seen,unsigned int count,
    uint64_t session,uint64_t config,uint64_t gap,uint64_t now)
{
    struct obs_discovery original;
    if(!m) return false;
    if(m->bound || m->blocked || !s || !s->configured || s->blocked ||
        !d || !seen || !gap || !count || count>OBS_LIFE_AP_MAX || s->count!=count ||
        d->count!=count || !obs_discovery_read(d,session,config,now,&original)) goto bad;
    for(unsigned int i=0;i<count;++i) {
        unsigned int n=0;
        const struct obs_scope_seen *row=NULL;
        for(unsigned int j=0;j<count;++j)
            if(seen[j].name && !strcmp(s->names[i],seen[j].name)) { row=&seen[j]; ++n; }
        if(n!=1 || !row || !row->enabled || !row->subscribed || !row->ap || !row->peer) goto bad;
        n=0;
        for(unsigned int j=0;j<count;++j)
            if(original.members[j].ap==row->ap && original.members[j].peer==row->peer) ++n;
        if(n!=1) goto bad;
        for(unsigned int j=0;j<i;++j)
            if(m->members[j].ap==row->ap || m->members[j].peer==row->peer) goto bad;
        m->members[i]=(struct obs_discovery_member){.ap=row->ap,.peer=row->peer};
    }
    m->session=session; m->config=config; m->gap=gap;
    m->discovery_id=original.serial; m->discovery_ms=original.captured_ms;
    m->count=count; m->bound=true;
    return true;
bad:
    obs_scope_revoke(m); return false;
}
bool obs_scope_current(const struct obs_scope_mapping *m,const struct obs_discovery *d,
    uint64_t session,uint64_t config,uint64_t gap,uint64_t now)
{
    struct obs_discovery original;
    if(!m || !d || !m->bound || m->blocked || !gap || m->session!=session ||
        m->config!=config || m->gap!=gap ||
        !obs_discovery_read(d,session,config,now,&original) ||
        original.count!=m->count || original.serial!=m->discovery_id ||
        original.captured_ms!=m->discovery_ms) return false;
    for(unsigned int i=0;i<m->count;++i) {
        unsigned int n=0;
        for(unsigned int j=0;j<original.count;++j)
            if(original.members[j].ap==m->members[i].ap &&
                original.members[j].peer==m->members[i].peer) ++n;
        if(n!=1) return false;
    }
    return true;
}

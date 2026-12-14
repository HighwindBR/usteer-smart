/* SPDX-License-Identifier: GPL-2.0-only */
#include "startup_scope.h"
#include "registry.h"
#include <string.h>
typedef char startup_scope_budget[sizeof(struct obs_startup_scope)<=1024u?1:-1];

static bool block(struct obs_startup_scope *s)
{
    uint64_t session=s->view.session;
    memset(s,0,sizeof(*s));
    s->view.session=session;
    s->blocked=true;
    return false;
}
static bool valid_view(const struct obs_startup_view *v)
{
    if(!v || !v->session || !v->gap || !v->revision || !v->count ||
       v->count>OBS_LIFE_AP_MAX) return false;
    for(unsigned int i=0;i<v->count;++i) {
        const struct obs_startup_member *m=&v->members[i];
        if(!m->ap || !m->peer || !m->context || m->context==UINT64_MAX ||
           !m->enabled || !m->subscribed || m->frequency<0 ||
           (m->frequency && !obs_frequency_supported((uint32_t)m->frequency)))
            return false;
        for(unsigned int j=0;j<i;++j)
            if(m->ap==v->members[j].ap || m->peer==v->members[j].peer ||
               m->context==v->members[j].context) return false;
    }
    return true;
}
static bool same_members(const struct obs_startup_view *a,const struct obs_startup_view *b)
{
    if(a->session!=b->session || a->config!=b->config || a->count!=b->count) return false;
    for(unsigned int i=0;i<a->count;++i)
        if(a->members[i].ap!=b->members[i].ap || a->members[i].peer!=b->members[i].peer)
            return false;
    return true;
}
static bool same_context(const struct obs_startup_member *a,const struct obs_startup_member *b)
{
    return a->context==b->context && a->frequency==b->frequency;
}
static bool original(const struct obs_startup_scope *s,const struct obs_discovery *d,uint64_t now)
{
    struct obs_discovery copy;
    if(!d || d->count!=s->view.count || d->serial!=s->discovery_id ||
       d->captured_ms!=s->discovery_ms || d->completed_ms!=s->discovery_completed_ms ||
       !obs_discovery_read(d,s->view.session,s->view.config,now,&copy)) return false;
    for(unsigned int i=0;i<s->view.count;++i) {
        unsigned int found=0;
        for(unsigned int j=0;j<copy.count;++j)
            if(copy.members[j].ap==s->view.members[i].ap &&
               copy.members[j].peer==s->view.members[i].peer) ++found;
        if(found!=1) return false;
    }
    return true;
}
static bool sources(const struct obs_startup_scope *s,const struct obs_req_pool *r,
    const struct obs_completed_pool *p,uint64_t now)
{
    return r && p && now && now>=s->floor_ms && now>=r->last_ms && now>=p->last_ms &&
        !r->blocked && !p->blocked && r->serial>=s->request_floor && p->serial>=s->capture_floor &&
        r->serial!=UINT64_MAX && p->serial!=UINT64_MAX &&
        (!p->session || p->session==s->view.session);
}
static void floor_set(struct obs_startup_scope *s,const struct obs_req_pool *r,
    const struct obs_completed_pool *p,uint64_t now)
{
    s->floor_ms=now; s->request_floor=r->serial; s->capture_floor=p->serial;
}
bool obs_startup_begin(struct obs_startup_scope *s,const struct obs_scope_mapping *m,
    const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now)
{
    if(!s || s->started || s->blocked || s->view.session || !v || !v->session) return false;
    s->view.session=v->session;
    if(!valid_view(v) || !m || !d || m->count!=v->count || d->count!=v->count ||
       !obs_scope_current(m,d,v->session,v->config,v->gap,now)) return block(s);
    for(unsigned int i=0;i<v->count;++i)
        if(m->members[i].ap!=v->members[i].ap || m->members[i].peer!=v->members[i].peer)
            return block(s);
    s->view=*v;
    s->original_gap=v->gap;
    s->discovery_id=d->serial; s->discovery_ms=d->captured_ms;
    s->discovery_completed_ms=d->completed_ms;
    if(!original(s,d,now) || !sources(s,r,p,now)) return block(s);
    floor_set(s,r,p,now);
    s->started=true;
    return true;
}
bool obs_startup_revoke(struct obs_startup_scope *s,uint64_t session)
{
    if(!s || !session || session!=s->view.session) return false;
    if(!s->blocked) (void)block(s);
    return true;
}
bool obs_startup_transition(struct obs_startup_scope *s,enum obs_startup_boundary kind,
    uint64_t ap,const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now)
{
    if(!s || !s->started || s->blocked || !v || v->session!=s->view.session) return false;
    const struct obs_startup_view *old=&s->view;
    if(!valid_view(v) || !same_members(old,v) || !original(s,d,now) ||
       !sources(s,r,p,now) || v->revision<=old->revision ||
       v->revision-old->revision!=1) return block(s);
    if(kind==OBS_STARTUP_CONTEXT) {
        if(!ap || v->gap<=old->gap || v->gap-old->gap!=1) return block(s);
    } else if(kind==OBS_STARTUP_REVISION) {
        if(ap || v->gap!=old->gap) return block(s);
    } else return block(s);
    bool found=false;
    for(unsigned int i=0;i<v->count;++i) {
        const struct obs_startup_member *a=&old->members[i],*b=&v->members[i];
        if(kind==OBS_STARTUP_CONTEXT && a->ap==ap) {
            /* Actual telemetry_context is issued by a global monotonic
             * counter; a new context must be newer than every retained AP. */
            for(unsigned int j=0;j<old->count;++j)
                if(b->context<=old->members[j].context) return block(s);
            if(a->frequency && !b->frequency) return block(s);
            found=true;
        } else if(!same_context(a,b)) return block(s);
    }
    if(kind==OBS_STARTUP_CONTEXT && !found) return block(s);
    s->view=*v;
    floor_set(s,r,p,now);
    return true;
}
enum obs_startup_status obs_startup_check(const struct obs_startup_scope *s,
    const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now)
{
    if(!s || !v || !v->session || v->session!=s->view.session) return OBS_STARTUP_INVALID;
    if(s->blocked) return OBS_STARTUP_BLOCKED;
    if(!s->started || !valid_view(v) || !same_members(&s->view,v) ||
       v->gap!=s->view.gap || v->revision!=s->view.revision ||
       !sources(s,r,p,now)) return OBS_STARTUP_INVALID;
    for(unsigned int i=0;i<v->count;++i)
        if(!same_context(&s->view.members[i],&v->members[i])) return OBS_STARTUP_INVALID;
    if(now>=s->discovery_ms && now-s->discovery_ms>=OBS_DISCOVERY_TTL_MS)
        return OBS_STARTUP_EXPIRED;
    if(!original(s,d,now)) return OBS_STARTUP_INVALID;
    for(unsigned int i=0;i<v->count;++i)
        if(!v->members[i].frequency) return OBS_STARTUP_WAIT_CONTEXT;
    /* Pending anywhere refuses candidate; no retention of old result. */
    for(unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
        if(r->slots[i].ticket) return OBS_STARTUP_WAIT_CAPTURE;
    uint64_t earliest=now,latest=0,ids[OBS_LIFE_AP_MAX]={0},tickets[OBS_LIFE_AP_MAX]={0};
    struct obs_completed_row clients[OBS_REG_CLIENT_MAX];
    unsigned int count=0;
    for(unsigned int i=0;i<v->count;++i) {
        const struct obs_startup_member *m=&v->members[i];
        struct obs_completed_fence f={v->session,m->ap,m->context,v->config,v->gap,
            v->revision,m->peer,m->frequency};
        struct obs_completed_ap cap;
        if(!obs_completed_read(p,f,now,&cap) || cap.capture_id<=s->capture_floor ||
           cap.request_ticket<=s->request_floor || cap.capture_id>p->serial ||
           cap.request_ticket>r->serial || cap.captured_ms<s->floor_ms ||
           cap.completed_ms<cap.captured_ms || now<cap.completed_ms ||
           now-cap.captured_ms>=OBS_REG_TTL_MS) return OBS_STARTUP_WAIT_CAPTURE;
        if(cap.count>OBS_COMPLETED_ROWS || cap.count>OBS_REG_CLIENT_MAX-count)
            return OBS_STARTUP_INVALID;
        for(unsigned int j=0;j<i;++j)
            if(ids[j]==cap.capture_id || tickets[j]==cap.request_ticket) return OBS_STARTUP_INVALID;
        ids[i]=cap.capture_id; tickets[i]=cap.request_ticket;
        if(cap.captured_ms<earliest) earliest=cap.captured_ms;
        if(cap.captured_ms>latest) latest=cap.captured_ms;
        for(unsigned int j=0;j<cap.count;++j) {
            struct obs_completed_row row=cap.rows[j];
            if(!row.client || !row.entry || !row.epoch) return OBS_STARTUP_INVALID;
            for(unsigned int k=0;k<count;++k)
                if(row.client==clients[k].client || row.entry==clients[k].entry)
                    return OBS_STARTUP_INVALID;
            clients[count++]=row;
        }
    }
    return latest-earliest<=OBS_REG_SKEW_MS?OBS_STARTUP_CANDIDATE:OBS_STARTUP_WAIT_CAPTURE;
}

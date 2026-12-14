/* SPDX-License-Identifier: GPL-2.0-only */
#include "continuity.h"
#include <string.h>
typedef char continuity_budget_check[sizeof(struct obs_continuity)<=4096?1:-1];

void obs_continuity_revoke(struct obs_continuity *s)
{
    if(!s) return;
    s->blocked=true; s->ready=false;
    memset(&s->active,0,sizeof(s->active));
}
static bool matches(const struct obs_continuity_authority *a,
    const struct obs_discovery *d)
{
    if(!a->verified || !a->event_continuity || !a->session || !a->gap ||
        !a->scope_token || !a->count || a->count>OBS_REG_AP_MAX ||
        !d->valid || d->active || d->bad || d->blocked || !d->serial ||
        !d->captured_ms || d->completed_ms<d->captured_ms ||
        d->session!=a->session || d->config!=a->config || d->count!=a->count)
        return false;
    for(unsigned int i=0;i<a->count;++i) {
        const struct obs_continuity_member *m=&a->members[i];
        unsigned int n=0;
        if(!m->ap || !m->peer || !m->scope_id) return false;
        for(unsigned int j=0;j<i;++j)
            if(a->members[j].ap==m->ap || a->members[j].peer==m->peer) return false;
        for(unsigned int j=0;j<d->count;++j)
            if(d->members[j].ap==m->ap && d->members[j].peer==m->peer) ++n;
        if(n!=1) return false;
    }
    return true;
}
bool obs_continuity_bind(struct obs_continuity *s,
    const struct obs_continuity_authority *a,const struct obs_discovery *d,uint64_t now)
{
    struct obs_discovery original;
    if(!s || !a || !d) return false;
    if(s->bound || s->blocked || !matches(a,d) ||
        !obs_discovery_read(d,a->session,a->config,now,&original)) {
        obs_continuity_revoke(s); return false;
    }
    s->authority=*a;
    s->active.session=a->session; s->active.config=a->config;
    s->active.gap=a->gap; s->active.scope_token=a->scope_token;
    s->active.discovery_id=d->serial; s->active.discovery_ms=d->captured_ms;
    s->active.count=a->count; s->last_ms=now; s->bound=true;
    return true;
}
static bool current_ok(const struct obs_continuity *s,const struct obs_discovery *d,
    const struct obs_closed_scope *c,uint64_t token)
{
    const struct obs_continuity_authority *a=&s->authority;
    if(!s->bound || !matches(a,d) || !c->authoritative || !c->continuous ||
        token!=a->scope_token || c->session!=a->session || c->config!=a->config ||
        c->gap!=a->gap || !c->revision || c->count!=a->count ||
        c->topology_id!=s->active.discovery_id || c->topology_ms!=s->active.discovery_ms ||
        d->serial!=s->active.discovery_id || d->captured_ms!=s->active.discovery_ms)
        return false;
    for(unsigned int i=0;i<a->count;++i) {
        const struct obs_continuity_member *m=&a->members[i];
        const struct obs_scope_member *x=&c->members[i];
        struct obs_completed_fence f=x->fence;
        /* canonical order is the independently configured order */
        if(f.ap!=m->ap || f.peer!=m->peer || x->scope_id!=m->scope_id ||
            f.session!=c->session || f.config!=c->config || f.gap!=c->gap ||
            f.revision!=c->revision || !f.context || f.context==UINT64_MAX ||
            f.frequency<=0 || !obs_frequency_supported((uint32_t)f.frequency)) return false;
    }
    return true;
}
static bool expired(const struct obs_continuity *s,uint64_t now)
{
    uint64_t start=s->ready?s->active.validated_ms:s->active.discovery_ms;
    return now<start || now-start>=OBS_REG_TTL_MS;
}
static bool collect(const struct obs_continuity *s,const struct obs_completed_pool *p,
    const struct obs_closed_scope *c,uint64_t now,uint64_t event_capture,struct obs_continuity_record *next)
{
    struct obs_completed_ap cap;
    uint64_t min=now,max=0;
    bool event_matched=!event_capture;
    *next=s->active;
    next->revision=c->revision;
    for(unsigned int i=0;i<c->count;++i) {
        if(!obs_completed_read(p,c->members[i].fence,now,&cap) ||
            !cap.capture_id || !cap.request_ticket || !cap.captured_ms ||
            cap.captured_ms<s->active.discovery_ms || cap.completed_ms<cap.captured_ms ||
            cap.completed_ms>now || cap.count>OBS_COMPLETED_ROWS ||
            (s->ready && (cap.capture_id<s->active.capture_ids[i] ||
                         cap.captured_ms<s->active.capture_ms[i]))) return false;
        for(unsigned int j=0;j<i;++j)
            if(next->capture_ids[j]==cap.capture_id) return false;
        if(cap.capture_id==event_capture && cap.completed_ms==now) event_matched=true;
        next->capture_ids[i]=cap.capture_id; next->capture_ms[i]=cap.captured_ms;
        if(cap.captured_ms<min) min=cap.captured_ms;
        if(cap.captured_ms>max) max=cap.captured_ms;
    }
    if(!event_matched || max-min>OBS_REG_SKEW_MS) return false;
    next->validated_ms=min;
    return true;
}
enum obs_continuity_status obs_continuity_observe(struct obs_continuity *s,
    const struct obs_discovery *d,const struct obs_completed_pool *p,
    const struct obs_closed_scope *c,uint64_t token,uint64_t event_capture,uint64_t now)
{
    struct obs_continuity_record next;
    if(!s || s->blocked) return OBS_CONT_BLOCKED;
    if(!d || !p || !c || !current_ok(s,d,c,token)) {
        obs_continuity_revoke(s); return OBS_CONT_SCOPE;
    }
    if(!now || now<s->last_ms) {
        obs_continuity_revoke(s); return OBS_CONT_CLOCK;
    }
    if(expired(s,now)) {
        obs_continuity_revoke(s); return OBS_CONT_EXPIRED;
    }
    s->last_ms=now;
    /* The pool's serial and terminal timestamp originate at record().
     * An old capture or a later invocation cannot masquerade as that event. */
    if(!event_capture || p->serial!=event_capture || p->last_ms!=now ||
        !collect(s,p,c,now,event_capture,&next)) return OBS_CONT_WAIT;
    bool event_member=false;
    for(unsigned int i=0;i<c->count;++i) {
        if(next.capture_ids[i]==event_capture) event_member=true;
        if(s->ready && next.capture_ids[i]<=s->active.capture_ids[i])
            return OBS_CONT_REPLAY;
    }
    if(!event_member || (s->ready && next.validated_ms<=s->active.validated_ms))
        return OBS_CONT_REPLAY;
    if(s->serial==UINT64_MAX) {
        obs_continuity_revoke(s); return OBS_CONT_BLOCKED;
    }
    next.lease_id=++s->serial;
    next.completed_ms=now;
    s->active=next; s->ready=true;
    return OBS_CONT_OK;
}
bool obs_continuity_read(const struct obs_continuity *s,const struct obs_discovery *d,
    const struct obs_completed_pool *p,const struct obs_closed_scope *c,uint64_t token,
    uint64_t now,struct obs_continuity_record *out)
{
    struct obs_continuity_record next;
    if(!out || (s && out==&s->active)) return false;
    memset(out,0,sizeof(*out));
    if(!s || !d || !p || !c || !s->ready || s->blocked || now<s->last_ms ||
        expired(s,now) || !current_ok(s,d,c,token) ||
        c->revision!=s->active.revision || !collect(s,p,c,now,0,&next)) return false;
    /* Do not claim a lease over different or pending captures. */
    for(unsigned int i=0;i<c->count;++i)
        if(next.capture_ids[i]!=s->active.capture_ids[i] ||
            next.capture_ms[i]!=s->active.capture_ms[i]) return false;
    *out=s->active;
    return true;
}

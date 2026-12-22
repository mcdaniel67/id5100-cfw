/* Received APRS messages for this station (receive only: no ack is sent). */
#ifndef ID5100_MESSAGE_DATA_H
#define ID5100_MESSAGE_DATA_H
struct message_view { char from[10], id[6], text[68]; };

/* A message addressed to our base callsign, any SSID; also inside one
 * third-party header, which is how an internet gateway relays it. Acks,
 * rejects and queries are not messages. */
static int message_parse(const uint8_t *p,unsigned n,const char *from,const struct aprs_call *own,
                         struct message_view *m)
{
    unsigned i,k=0;
    wipe(m,sizeof *m);
    for (i=0;i<9 && from[i];++i) m->from[i]=from[i];
    if (n && *p=='}') {
        for (i=1;i<n && p[i]!='>';++i) {
            if (i>9 || p[i]<=' ' || p[i]>'~') return 0;
            m->from[i-1]=(char)p[i];
        }
        if (i<2 || i>=n) return 0;
        for (k=i-1;k<10;++k) m->from[k]=0;
        while (i<n && p[i]!=':') ++i;
        if (++i>=n) return 0;
        p+=i; n-=i;
    }
    if (n<12 || p[0]!=':' || p[10]!=':') return 0;
    for (i=0;i<6 && own->call[i];++i) if (p[1+i]!=(uint8_t)own->call[i]) return 0;
    if (!i || (p[1+i]!=' ' && p[1+i]!='-')) return 0;
    p+=11; n-=11;
    while (n && (p[n-1]=='\r' || p[n-1]=='\n')) --n;
    if (!n || *p=='?') return 0;
    if (n>3 && n<=8 && ((p[0]=='a' && p[1]=='c' && p[2]=='k') || (p[0]=='r' && p[1]=='e' && p[2]=='j'))) {
        for (i=3;i<n && ((p[i]>='0' && p[i]<='9') || (p[i]>='A' && p[i]<='Z') ||
                        (p[i]>='a' && p[i]<='z') || p[i]=='}');++i) {}
        if (i==n) return 0;
    }
    for (i=0;i<n && p[i]!='{';++i)
        if (i<67) m->text[i]=(char)(p[i]>=' ' && p[i]<='~'?p[i]:'.');
    if (i<n) for (k=0,++i;i<n && k<5 && p[i]>' ' && p[i]<='~' && p[i]!='}';++i) m->id[k++]=(char)p[i];
    return m->text[0]!=0;
}
static int same_text(const char *a,const char *b,unsigned n)
{
    for (unsigned i=0;i<n;++i) {
        if (a[i]!=b[i]) return 0;
        if (!a[i]) break;
    }
    return 1;
}
/* 1 for a new message. A sender repeats until acked (or a digipeater does):
 * those copies only refresh the time. */
static int message_store(const struct message_view *m,uint32_t now)
{
    struct inbox *box=&DRIVE->inbox;
    for (unsigned i=0;i<INBOX_SIZE;++i) {
        struct inbox_message *s=&box->message[i];
        if (s->from[0] && same_text(s->from,m->from,10) && same_text(s->id,m->id,6) &&
            same_text(s->text,m->text,68) && now-s->when<(m->id[0]?3600000u:300000u)) {
            s->when=now;
            return 0;
        }
    }
    for (unsigned i=INBOX_SIZE-1;i;--i) box->message[i]=box->message[i-1];
    struct inbox_message *s=&box->message[0];
    s->when=now;
    for (unsigned i=0;i<10;++i) s->from[i]=m->from[i];
    for (unsigned i=0;i<6;++i) s->id[i]=m->id[i];
    for (unsigned i=0;i<68;++i) s->text[i]=m->text[i];
    box->unread=(uint8_t)((box->unread<<1 | 1u) & ((1u<<INBOX_SIZE)-1u));
    return 1;
}
static unsigned messages_unread(void)
{
    unsigned n=0;
    for (unsigned bits=DRIVE->inbox.unread;bits;bits>>=1) n+=bits&1u;
    return n;
}
static int message_packet(const uint8_t *frame,unsigned n,const char *from,uint32_t now)
{
    struct message_view m;
    unsigned i;
    const struct aprs_config *own=&aprs_settings_active()->packet;
    if (!aprs_config_configured(own)) return 0;
    for (i=13;i<n && !(frame[i]&1u);i+=7) {}
    if (i+3>=n || frame[i+1]!=3 || frame[i+2]!=0xf0) return 0;
    return message_parse(frame+i+3,n-i-3,from,&own->source,&m) && message_store(&m,now);
}
#endif

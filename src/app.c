/*
 * Moonlight's UI flow: splash, client identity, main menu, settings, pairing,
 * app grid with box art, and the streaming session. Shared by the libxenon
 * build and the Xbox 360 SDK build; platform specifics come from platform.h.
 *
 * Kept valid as both C99 and C++ (the SDK build compiles it as C++): explicit
 * casts from void*, no designated initialisers or compound literals.
 *
 * Slow operations (network requests, pairing, key generation) run in a
 * background thread while the UI keeps a spinner moving.
 */
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <errno.h>
#include "session_history.h"
#include "library_state.h"

#include <Limelight.h>

#include "platform.h"
#include "audio.h"
#include "config.h"
#include "aurora_launch.h"
#ifdef _XBOX
#include "aurora_shortcuts.h"
#include "aurora_paths.h"
#include "app_catalog.h"
#endif
#include "app_list_cache.h"
#include "app_identity.h"
#include "performance.h"
#include "crypto.h"
#include "gamestream.h"
#include "input.h"
#include "settings_layout.h"
#include "adaptive_stream.h"
#include "stick_calibration.h"
#include "mdns.h"
#include "host_cache.h"
#include "connection_flow.h"
#include "product_features.h"
#define PROFILE_LINK_LOG(text) plat_log(text)
#include "profile_links.h"
#include "launch_cover.h"
#include "launch_settings.h"
#include "wake.h"
#include "home_art.h"
#include "video.h"
#include "ui/ui.h"
#include "ui/draw.h"
#include "ui/image.h"
#include "ui/cover_cache.h"
#include "cover_disk.h"
#include "cover_decode.h"
#include "wallpaper.h"

#define MAX_APPS 64

static struct config cfg;
static bool aurora_direct_active;
static struct moonx_launch_data aurora_direct_data;
static struct client_identity identity;
static struct gs_server server;
static bool have_identity;
static bool server_ok;
static char server_error[200];

/* App list of the current host, kept for names and box art. */
static struct gs_app apps[MAX_APPS];
static uint32_t *app_art[MAX_APPS]; /* views into bounded stable-key cache */
static plat_thread *art_worker;
static uint32_t art_generation[MAX_APPS];
static int app_count;
static struct app_list_cache app_cache;

static struct session_history session_history;
static struct library_favorites favorites;
static bool history_save_failed;
static void history_menu(void);
static void advisor_menu(void);
static int settings_initial_group=-1;
static int navigation_pending=-1;
/* Active only while settings own the controller; nested dialogs unwind on tab changes. */
static int settings_navigation_page=-1;
static void host_options_menu(void);
static void *quit_task(void *arg);
static void manage_host(void);
static bool host_details(void);
static bool recover_host_ui(void);
static const char *host_key(void);
static int selected_host_index(void);
static const char *host_alias(void);
static const char *host_display_name(void);
static const char *host_saved_identity(void);
static unsigned profile_label_revision;
static bool wake_host(void);
static struct home_art_cache home_art;
static void ui_memory_menu(void);
static void network_diagnostics_menu(void);
static void latency_diagnostics_menu(void);
static void launch_defaults_menu(void);
#ifdef _XBOX
static void aurora_integration_menu(void);
static void artwork_cache_menu(void);
#endif
static bool tab_key(int key,int page)
{
    if(!(key&(LB_FLAG|RB_FLAG)))return false;
    /* LB/RB switch between the two destinations drawn on every menu: Home and Client Settings. */
    navigation_pending=page==UI_SETTINGS?UI_HOME:UI_SETTINGS;return true;
}

/* ------------------------------------------------------------ input */

static int wait_button(void)
{
    int b;
    if(settings_navigation_page>=0 && navigation_pending>=0)return B_FLAG;

    while ((b = input_menu_pressed()) == 0)
        plat_sleep_ms(16);
    if(settings_navigation_page>=0 && tab_key(b,settings_navigation_page))return B_FLAG;
    return b;
}

/* ------------------------------------------------------------ background tasks */

struct task {
    void *(*fn)(void *);
    void *arg;
    void *ret;
    volatile int done;
    uint32_t started_ms,finished_ms;
};

static void *task_entry(void *p)
{
    struct task *t = (struct task *)p;

    t->started_ms=plat_now_ms();t->ret = t->fn(t->arg);t->finished_ms=plat_now_ms();
    plat_atomic_store(&t->done,1);
    return NULL;
}

struct busy_view {
    const char *title;
    char message[200];
};

/* Set once video owns the screen, so the busy screen stops drawing. */
static volatile bool ui_suspended;
static const char *home_key(void);
static void art_drain(void);
static void remember_played_art(int id);
static void stop_art_loader(plat_thread **loader);
static void art_pause(bool pause);
#ifdef _XBOX
static volatile int launch_handoff;
static bool launch_connecting;
static struct ui_app launch_app;
static uint32_t launch_ui_started;
static char launch_pair_pin[5];
static void launch_drop_art(void);
static void art_launch_tick(void);
static void art_launch_begin(int id);
static void art_pause(bool pause);

static void draw_launch(void *ctx,uint32_t t)
{(void)ctx;(void)t; /* Status is published by the actual connection callbacks. */}
#endif
static unsigned task_generation,session_generation;
static bool task_start_failed;
static volatile int task_cancel,task_phase;
static bool task_was_cancelled,task_timed_out,task_interrupt_transport;
static unsigned task_limit_ms=30000;
static void task_state(int state){plat_atomic_store(&task_phase,state);}

static void message(int icon,const char *title,const char *body);

/* Runs fn(arg) in a background thread and animates draw(ctx, t) until it finishes. */
static void *run_task(void *(*fn)(void *), void *arg, void (*draw)(void *ctx, uint32_t t), void *ctx)
{
    struct task t;
    plat_thread *th;
    uint32_t begun=plat_now_ms(),next_draw=begun+40;

    unsigned operation=++task_generation;
    unsigned limit=task_limit_ms;task_limit_ms=30000;
    task_start_failed=false;task_was_cancelled=false;task_timed_out=false;plat_atomic_store(&task_cancel,0);
    gs_set_request_cancel(&task_cancel);
    char operation_log[128];snprintf(operation_log,sizeof(operation_log),"[OP] begin generation=%u cancel=0 limit=%u\n",operation,limit);plat_log(operation_log);
    t.fn = fn;
    t.arg = arg;
    t.ret = NULL;
    t.done = false;
    th = plat_thread_start(task_entry, &t);
    if (th == NULL) {
        task_start_failed=true;gs_set_request_cancel(NULL);
        message(ICON_ERROR,"Background task unavailable","The operation was not started. Free resources and try again.");
        return NULL;
    }
    while (!plat_atomic_load(&t.done)) {
        uint32_t now=plat_now_ms();
        int key=input_menu_pressed();
        if((key&B_FLAG) || now-begun>=limit) {
            plat_atomic_store(&task_cancel,1);task_state(HOST_CANCELLING);art_pause(true);
            if(key&B_FLAG)task_was_cancelled=true;else task_timed_out=true;
            next_draw=now;
        }
        if(plat_atomic_load(&task_cancel) && task_interrupt_transport)LiInterruptConnection();
#ifdef _XBOX
        if(launch_active()) {
            if(!aurora_direct_active)art_launch_tick();
            launch_command(plat_atomic_load(&task_cancel)!=0,(key&X_FLAG)!=0);
            if(launch_cancelled() && launch_connecting)LiInterruptConnection();
            if(plat_atomic_load(&launch_handoff)==1) {
                /* Same launch clock/textures survive the ownership transfer. */
                plat_release_menu_textures();launch_drop_art();
                ui_suspended=true;plat_atomic_store(&launch_handoff,2);
            }
        }
#endif
        if (!ui_suspended && (int32_t)(now-next_draw)>=0) {
            draw(ctx, now);
#ifdef _XBOX
            if(launch_active())launch_present();else
#endif
            ui_present();
#ifdef _XBOX
            next_draw=now+(launch_active()?16:40);
#else
            next_draw=now+40;
#endif
        }
        if(!plat_atomic_load(&t.done))plat_sleep_ms(4);
    }
    plat_thread_join(th);
    gs_set_request_cancel(NULL);task_state(HOST_IDLE);
    uint32_t total=plat_now_ms()-begun,worker=t.finished_ms-t.started_ms;
    char timing[192];snprintf(timing,sizeof(timing),"[NET] run_task total: %u ms; worker %u ms; dispatch %u ms; return/UI %u ms; generation=%u cancel=%d timeout=%d\n",
        total,worker,t.started_ms-begun,total-(t.finished_ms-begun),operation,task_was_cancelled,task_timed_out);plat_log(timing);
    return t.ret;
}

static void draw_busy(void *ctx, uint32_t t)
{
    struct busy_view *v = (struct busy_view *)ctx;
    int phase=plat_atomic_load(&task_phase);
#ifdef _XBOX
    if(launch_active()){launch_set_status(phase==HOST_CANCELLING?LAUNCH_CANCELLING:LAUNCH_RESOLVING);return;}
#endif
    ui_draw_busy(v->title,phase!=HOST_IDLE?host_phase_text(phase):v->message[0]?v->message:"B cancels.",t);
}

static void *run_busy(const char *title, const char *message, void *(*fn)(void *), void *arg)
{
    struct busy_view v;

    v.title = title;
    v.message[0] = '\0';
    if (message)
        snprintf(v.message, sizeof(v.message), "%s", message);
    return run_task(fn, arg, draw_busy, &v);
}

/* ------------------------------------------------------------ messages */

static void message(int icon, const char *title, const char *body)
{
    ui_draw_message(icon, title, body);
    ui_present();
    while (!(wait_button() & (A_FLAG | B_FLAG)))
        ;
}

/* ------------------------------------------------------------ host state */

static const char *app_name(int id)
{
    int i;

    for (i = 0; i < app_count; i++)
        if (apps[i].id == id)
            return apps[i].name;
    for(i=0;i<session_history.count;i++)
        if(session_history.records[i].app_id==id && !strcmp(session_history.records[i].host,host_key()))
            return session_history.records[i].app;
    return NULL;
}

static struct ui_host host_view(void)
{
    static char detail[220], running[80];
    struct ui_host h;

    h.name = host_display_name();
    h.address = cfg.host;
    h.state = HOST_UNKNOWN;
    h.running_app = NULL;
    h.detail = NULL;
    if (!cfg.host[0])
        return h;
    if (!server_ok) {
        h.state = HOST_OFFLINE;
        h.detail = server_error[0] ? server_error : NULL;
        return h;
    }
    h.name = host_alias()?host_alias():server.hostname;
    h.state = server.paired ? HOST_PAIRED : HOST_UNPAIRED;
    if (server.current_game) {
        const char *n = app_name(server.current_game);
        snprintf(running, sizeof(running), "%s", n ? n : "A game or app");
        h.running_app = running;
    }
    snprintf(detail, sizeof(detail), "%s %s", server.is_nvidia ? "GeForce Experience" : "GameStream host",
             server.app_version);
    h.detail = detail;
    return h;
}

static unsigned short host_port(const char *ip);
static void remember_server(const struct gs_server *srv);
static void host_offline(const char *ip);

struct refresh_job {
    struct gs_server result;
    char ip[64],uuid[80],error[200];unsigned short port;
    bool ok,mismatch,discovery;
};
static bool refresh_probe(struct refresh_job *j,const char *ip,unsigned short port,unsigned ms)
{
    struct gs_server candidate;memset(&candidate,0,sizeof(candidate));
    bool ok=gs_wake_probe(&candidate,ip,port,(int)ms,&task_cancel);
    if(ok && j->uuid[0] && !wake_identity(j->uuid,candidate.uuid)){j->mismatch=true;ok=false;}
    if(ok){j->result=candidate;j->result.wake_cancel=NULL;return true;}
    gs_server_free(&candidate);return false;
}
static void *refresh_task(void *arg)
{
    struct refresh_job *j=(struct refresh_job*)arg;
    task_state(HOST_PROBING);
    bool found=refresh_probe(j,j->ip,j->port,HOST_PROBE_MS);
    /* One shared LAN query. Names, TXT labels and MACs never authenticate a PC.
     * Legacy records without UUID cannot safely follow an address change. */
    if(!found && j->uuid[0] && j->discovery && !plat_atomic_load(&task_cancel)) {
        task_state(HOST_FINDING);
        struct mdns_state scan;memset(&scan,0,sizeof(scan));
        struct mdns_candidate tried[MDNS_MAX];int tried_count=0;
        uint32_t deadline=plat_now_ms()+HOST_DISCOVERY_MS,next_query=0;
        if(mdns_open()) {
            mdns_send(MDNS_SERVICE,12);
            while(!found && !plat_atomic_load(&task_cancel) && host_remaining(plat_now_ms(),deadline,HOST_DISCOVERY_MS)) {
                mdns_poll(&scan);uint32_t now=plat_now_ms();
                if(!next_query || (int32_t)(now-next_query)>=0) {
                    mdns_send(MDNS_SERVICE,12);
                    for(int i=0;i<MDNS_MAX;i++)if(scan.services[i].ptr) {
                        struct mdns_service *v=scan.services+i;
                        mdns_send(v->target[0]?v->target:v->instance,v->target[0]?1:33);
                    }
                    next_query=now+1000;
                }
                struct mdns_candidate candidates[MDNS_MAX];int n=mdns_candidates(&scan,candidates,MDNS_MAX);
                for(int i=0;i<n && !found && !plat_atomic_load(&task_cancel);i++) {
                    bool seen=false;for(int k=0;k<tried_count;k++)if(tried[k].port==candidates[i].port && !strcmp(tried[k].ip,candidates[i].ip))seen=true;
                    unsigned left=host_remaining(plat_now_ms(),deadline,800);
                    if(seen || !left || tried_count>=MDNS_MAX)continue;
                    tried[tried_count++]=candidates[i];
                    found=refresh_probe(j,candidates[i].ip,candidates[i].port,left);
                }
                if(!found)plat_sleep_ms(10);
            }
        }
        mdns_close();
    }
    if(found && !plat_atomic_load(&task_cancel)) {
        char ip[64],uuid[80];strcpy(ip,j->result.address);strcpy(uuid,j->result.uuid);
        unsigned short port=j->result.http_port,secure_port=j->result.https_port;
        gs_server_free(&j->result);memset(&j->result,0,sizeof(j->result));j->result.https_port=secure_port;
        task_state(HOST_AUTHENTICATING);
        j->result.cancel=&task_cancel;
        j->ok=gs_server_info_port(&j->result,ip,port,HOST_AUTH_MS);
        /* Check again on the authenticated response, before publishing endpoint. */
        if(j->ok && uuid[0] && !wake_identity(uuid,j->result.uuid)){j->ok=false;j->mismatch=true;}
    }
    if(!j->ok)snprintf(j->error,sizeof(j->error),"%s",j->mismatch?
        "The address belongs to a different PC. Its identity was rejected.":
        j->uuid[0]?"We couldn't find this PC on the local network.":
        "This legacy host has no saved server identity. Reconnect at its known address or choose the PC in Hosts to upgrade it.");
    return NULL;
}
static void refresh_server(void)
{
    if(!cfg.host[0]){server_ok=false;return;}
#ifdef _XBOX
    if(aurora_direct_active)plat_direct_launch_stage("host network resolve begin");
#endif
    struct refresh_job job;memset(&job,0,sizeof(job));
    snprintf(job.ip,sizeof(job.ip),"%s",cfg.host);snprintf(job.uuid,sizeof(job.uuid),"%s",host_saved_identity());
    job.port=host_port(cfg.host);job.discovery=aurora_direct_active || cfg.mdns_discovery;
    struct ui_host view=host_view();char title[128];
    snprintf(title,sizeof(title),ui_translate("Connecting to %s"),view.name && *view.name?view.name:"PC");
    server_ok=false;server_error[0]=0;
    run_busy(title,NULL,refresh_task,&job);
    if(job.ok && !job.uuid[0] && job.result.uuid[0] && !task_was_cancelled) {
        /* Old files have no server binding to authenticate against. A client
         * certificate may be paired with several PCs, so require one explicit
         * confirmation instead of assigning history/pairing to a reused IP. */
        struct ui_setting rows[]={{"Cancel","Back","Keep the existing saved record."},
            {"Confirm this PC",job.result.hostname[0]?job.result.hostname:"Streaming PC",job.result.uuid}};
        int choice=0;
        for(;;){ui_draw_settings_page("Confirm saved PC identity",rows,2,choice);ui_present();int key=wait_button();
            if(key&B_FLAG){job.ok=false;task_was_cancelled=true;break;}
            if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
            if(key&A_FLAG){if(!choice){job.ok=false;task_was_cancelled=true;}break;}}
    }
    if(job.ok && !task_was_cancelled && !task_start_failed) {
        gs_server_free(&server);server=job.result;memset(&job.result,0,sizeof(job.result));
        server.wake_cancel=NULL;server.cancel=NULL;server.info_timeout_ms=0;
        server.info.address=server.address;server.info.serverInfoAppVersion=server.app_version;
        server.info.serverInfoGfeVersion=server.gfe_version;server.info.rtspSessionUrl=server.rtsp_session_url;
        /* Selected identity is authoritative even when an old cache entry is missing. */
        snprintf(cfg.host,sizeof(cfg.host),"%s",server.address);
        if(server.uuid[0])snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",server.uuid);
        server_ok=true;remember_server(&server);if(!aurora_direct_active)config_save(&cfg);
        if(aurora_direct_active){plat_log("[Aurora] host resolved\n");
#ifdef _XBOX
            plat_direct_launch_stage("host network resolved");
#endif
        }
    } else {
#ifdef _XBOX
        if(aurora_direct_active)plat_direct_launch_stage("host network resolve failed");
#endif
        host_offline(job.ip);
        snprintf(server_error,sizeof(server_error),"%s",task_start_failed?"Background task unavailable":task_was_cancelled?"Connection cancelled":job.error);
    }
    gs_server_free(&job.result);
}

/* Menu-only discovery. A single worker validates candidates; UI owns all cache/socket writes.
 * Leaving Home drains the worker with a responsive screen before ANY foreground gs_* call.
 * Streaming and Library therefore have no discovery worker, UDP polling or cache writes. */
static struct host_cache hosts;
static struct game_bindings game_bindings;
static char library_query[CONFIG_PROFILE_NAME_BYTES];
static int selected_host_index(void)
{
    for(int i=0;i<hosts.count;i++)if(cfg.host_uuid[0]?wake_identity(cfg.host_uuid,hosts.hosts[i].uuid):!strcmp(hosts.hosts[i].ip,cfg.host))return i;
    return -1;
}
static const char *host_alias(void)
{int i=selected_host_index();return i>=0 && hosts.hosts[i].alias[0]?hosts.hosts[i].alias:NULL;}
static const char *host_saved_identity(void)
{
    if(cfg.host_uuid[0])return cfg.host_uuid;
    const char *uuid="";int matches=0;
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,cfg.host)){matches++;uuid=hosts.hosts[i].uuid;}
    /* Recover a missing selection binding only from one unambiguous saved
     * endpoint record; names and another PC at the same IP are insufficient. */
    return matches==1?uuid:"";
}
static const char *host_display_name(void)
{
    int i=selected_host_index();if(i>=0){const struct cached_host *h=hosts.hosts+i;return h->alias[0]?h->alias:h->name[0]?h->name:"Your streaming PC";}
    return "Your streaming PC";
}
static const char *host_key(void)
{
    static char key[96];const char *uuid=cfg.host_uuid;
    int index=selected_host_index();if(!*uuid && index>=0)uuid=hosts.hosts[index].uuid;
    if(*uuid){snprintf(key,sizeof(key),"uuid:%s",uuid);for(char *p=key;*p;p++)if(*p>='A'&&*p<='Z')*p+='a'-'A';return key;}
    return cfg.host;
}
static const char *host_label(const char *key)
{
    for(int i=0;i<hosts.count;i++) {
        const struct cached_host *h=hosts.hosts+i;
        if(!strcmp(key,h->ip) || (!strncmp(key,"uuid:",5) && h->uuid[0] && wake_identity(h->uuid,key+5)))return h->alias[0]?h->alias:h->name[0]?h->name:h->ip;
    }
    return key;
}
static void migrate_host_records(const char *ip,const char *key)
{
    if(!strcmp(ip,key))return;bool history_changed=false,favorites_changed=false,bindings_changed=false;
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,ip)){history_text(session_history.records[i].host,96,key);history_changed=true;}
    for(int i=0;i<favorites.count;i++)if(!strcmp(favorites.entries[i].host,ip)) {
        if(library_favorite_has(&favorites,key,favorites.entries[i].id)){memmove(favorites.entries+i,favorites.entries+i+1,(--favorites.count-i)*sizeof(favorites.entries[0]));i--;}
        else history_text(favorites.entries[i].host,96,key);favorites_changed=true;
    }
    for(int i=0;i<game_bindings.count;i++)if(!strcmp(game_bindings.items[i].host,ip)) {
        if(binding_find(&game_bindings,key,game_bindings.items[i].app)>=0){memmove(game_bindings.items+i,game_bindings.items+i+1,(--game_bindings.count-i)*sizeof(game_bindings.items[0]));i--;}
        else strcpy(game_bindings.items[i].host,key);bindings_changed=true;
    }
    if(history_changed){char text[SESSION_HISTORY_BYTES];size_t n=history_encode(&session_history,text,sizeof(text));if(n)storage_write("sessions.tsv",text,n);}
    if(favorites_changed){char text[8192];size_t n=library_favorites_encode(&favorites,text,sizeof(text));if(n)storage_write("favorites.tsv",text,n);}
    if(bindings_changed && !game_bindings.read_only){char text[8192];size_t n=bindings_encode(&game_bindings,text,sizeof(text));if(n)storage_write("game-bindings.tsv",text,n);}
}
static struct mdns_state dns;
static plat_thread *probe_thread;
static struct {
    struct gs_server result;
    char ip[64];unsigned short port;
    bool ok;volatile int done,cancel;
} probe;
static uint32_t next_discovery,next_resolve,next_socket_retry,next_dns_poll;
static int discovery_round,resolve_cursor;
static bool host_cache_save_failed,mdns_ready;
static struct {char ip[64];unsigned short port;uint32_t checked;bool used;} attempts[32];

static void host_offline(const char *ip)
{
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,ip)) {hosts.hosts[i].online=false;hosts.hosts[i].paired=false;}
}
static void save_hosts(void)
{
    char text[8192];size_t n=host_cache_encode(&hosts,text,sizeof(text));
    host_cache_save_failed=(!n && hosts.count!=0) || !storage_write("hosts.tsv",text,n);
}
static unsigned short host_port(const char *ip)
{
    int selected=selected_host_index();if(selected>=0 && !strcmp(ip,cfg.host))return hosts.hosts[selected].port;
    for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,ip))return hosts.hosts[i].port;
    return 47989;
}
static void *probe_task(void *arg)
{
    (void)arg;
    probe.result.cancel=&probe.cancel;
    probe.ok=gs_server_info_port(&probe.result,probe.ip,probe.port,1200);
    plat_atomic_store(&probe.done,1);return NULL;
}
static void remember_server(const struct gs_server *srv)
{
    struct cached_host h;memset(&h,0,sizeof(h));
    snprintf(h.uuid,sizeof(h.uuid),"%s",srv->uuid);snprintf(h.name,sizeof(h.name),"%s",srv->hostname);
    snprintf(h.ip,sizeof(h.ip),"%s",srv->address);h.port=srv->http_port;h.online=true;h.paired=srv->paired;
    time_t seen=time(NULL);h.last_seen=seen>0?(uint32_t)seen:0;h.pairing_saved=srv->paired;
    snprintf(h.mac,sizeof(h.mac),"%s",srv->mac);
    char previous[64]="";
    for(int i=0;i<hosts.count;i++)if(h.uuid[0] && hosts.hosts[i].uuid[0] && wake_identity(hosts.hosts[i].uuid,h.uuid))snprintf(previous,sizeof(previous),"%s",hosts.hosts[i].ip);
    int index=host_cache_upsert(&hosts,&h);
    if(index>=0 && h.uuid[0]) {
        char key[96];snprintf(key,sizeof(key),"uuid:%s",h.uuid);for(char *p=key;*p;p++)if(*p>='A'&&*p<='Z')*p+='a'-'A';
        int same_address=0;for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,h.ip))same_address++;
        if(same_address<=1)migrate_host_records(h.ip,key);if(previous[0] && same_address<=1)migrate_host_records(previous,key);
        if(!cfg.host_uuid[0] && !strcmp(cfg.host,h.ip)){strcpy(cfg.host_uuid,h.uuid);config_save(&cfg);}
        if(previous[0] && !strcmp(cfg.host,previous) && strcmp(previous,h.ip) && wake_identity(cfg.host_uuid,h.uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",h.ip);config_save(&cfg);}
    }
    save_hosts();
}
static bool discovery_collect(void)
{
    if(!probe_thread || !plat_atomic_load(&probe.done))return false;
    plat_thread_join(probe_thread);probe_thread=NULL;
    if(plat_atomic_load(&probe.cancel)){gs_server_free(&probe.result);return false;}
    if(probe.ok) {
        for(int i=0;i<hosts.count;i++)if(!hosts.hosts[i].uuid[0] && !strcmp(hosts.hosts[i].ip,probe.ip)) {
            /* A legacy IP alone does not authorize moving any saved history
             * or pairing, including PCs other than the active selection. */
            if(!strcmp(cfg.host,probe.ip)){server_ok=false;snprintf(server_error,sizeof(server_error),"Select this PC to confirm its server identity.");}
            gs_server_free(&probe.result);return true;
        }
        remember_server(&probe.result);
        if(!cfg.host[0]) {snprintf(cfg.host,sizeof(cfg.host),"%s",probe.ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",probe.result.uuid);config_save(&cfg);}
        if(!strcmp(cfg.host,probe.ip) && (!cfg.host_uuid[0] || wake_identity(cfg.host_uuid,probe.result.uuid))) {
            gs_server_free(&server);server=probe.result;memset(&probe.result,0,sizeof(probe.result));
            /* Published host metadata must never retain a finished worker token. */
            server.cancel=NULL;server.wake_cancel=NULL;
            server.info.address=server.address;server.info.serverInfoAppVersion=server.app_version;
            server.info.serverInfoGfeVersion=server.gfe_version;server.info.rtspSessionUrl=server.rtsp_session_url;
            server.info_timeout_ms=0;server_ok=true;server_error[0]=0;
        } else if(!strcmp(cfg.host,probe.ip) && cfg.host_uuid[0]) {
            server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");
        }
    } else {
        host_offline(probe.ip);
        if(!strcmp(cfg.host,probe.ip)) {server_ok=false;snprintf(server_error,sizeof(server_error),"Host offline");}
    }
    gs_server_free(&probe.result);return true;
}
static void discovery_pause(void)
{
    mdns_close();mdns_ready=false;
    plat_atomic_store(&probe.cancel,1);
    uint32_t last=0;
    while(probe_thread && !plat_atomic_load(&probe.done)) {
        uint32_t now=plat_now_ms();
        if(now-last>=40) {
#ifdef _XBOX
            if(launch_active()){launch_set_status(LAUNCH_RESOLVING);launch_present();}else
#endif
            {ui_draw_busy("Checking host",NULL,now);ui_present();}last=now;
        }
        if(input_menu_pressed()&B_FLAG){plat_atomic_store(&probe.cancel,1);
#ifdef _XBOX
            if(launch_active())launch_command(true,false);
#endif
        }
        plat_sleep_ms(4);
    }
    discovery_collect();
}
static bool probe_start(const char *ip,unsigned short port,uint32_t now)
{
    int slot=-1;
    for(int i=0;i<32;i++) {
        if(attempts[i].used && attempts[i].port==port && !strcmp(attempts[i].ip,ip)) {
            if(now-attempts[i].checked<60000)return false;
            slot=i;break;
        }
        if((!attempts[i].used || now-attempts[i].checked>=60000) && slot<0)slot=i;
    }
    if(slot<0)return false;
    snprintf(attempts[slot].ip,sizeof(attempts[slot].ip),"%s",ip);attempts[slot].port=port;attempts[slot].checked=now;attempts[slot].used=true;
    memset(&probe,0,sizeof(probe));snprintf(probe.ip,sizeof(probe.ip),"%s",ip);probe.port=port;
    probe_thread=plat_thread_start(probe_task,NULL);
    /* Never perform HTTP inline if thread creation failed. */
    return probe_thread!=NULL;
}
static bool discovery_tick(void)
{
    uint32_t now=plat_now_ms();bool changed=discovery_collect();
    if(cfg.mdns_discovery && have_identity) {
        if(!next_socket_retry || (int32_t)(now-next_socket_retry)>=0) {
            bool ready=mdns_open();
            if(ready && !mdns_ready){next_discovery=now;plat_log("[MDNS] multicast discovery ready\n");}
            if(!ready)plat_log("[MDNS] multicast unavailable; cached/manual hosts remain available\n");
            mdns_ready=ready;next_socket_retry=now+(ready?1000:30000);
        }
        if(!next_discovery || (int32_t)(now-next_discovery)>=0) {
            memset(&dns,0,sizeof(dns));mdns_send(MDNS_SERVICE,12);
            static const uint32_t intervals[]={2000,5000,15000,60000};
            next_discovery=now+intervals[discovery_round<3?discovery_round++:3];
        }
        if(!next_dns_poll || (int32_t)(now-next_dns_poll)>=0){mdns_poll(&dns);next_dns_poll=now+100;}
        if(!next_resolve || (int32_t)(now-next_resolve)>=0) {
            /* Resolve split packets without a burst of per-frame queries. */
            for(int step=0;step<MDNS_MAX;step++) {
                struct mdns_service *v=dns.services+(resolve_cursor++%MDNS_MAX);
                if(!v->ptr)continue;
                mdns_send(v->target[0]?v->target:v->instance,v->target[0]?1:33);break;
            }
            next_resolve=now+1000;
        }
    }
    if(probe_thread || !have_identity)return changed;
    /* Cached hosts are validated before newly discovered IPs. */
    for(int i=0;i<hosts.count;i++)if(probe_start(hosts.hosts[i].ip,hosts.hosts[i].port,now))return changed;
    if(cfg.mdns_discovery) {
        struct mdns_candidate candidates[MDNS_MAX];int n=mdns_candidates(&dns,candidates,MDNS_MAX);
        for(int i=0;i<n;i++)if(probe_start(candidates[i].ip,candidates[i].port,now))break;
    }
    return changed;
}

/* ------------------------------------------------------------ IP editor */

static bool edit_ip(char *ip, size_t len)
{
    int o[4] = { 192, 168, 1, 2 }, sel = 0;

    sscanf(ip, "%d.%d.%d.%d", &o[0], &o[1], &o[2], &o[3]);
    for (;;) {
        int b;

        ui_draw_ip_editor(o, sel);
        ui_present();
        b = wait_button();
        if (b & LEFT_FLAG) sel = (sel + 3) % 4;
        if (b & RIGHT_FLAG) sel = (sel + 1) % 4;
        if (b & UP_FLAG) o[sel] = (o[sel] + 1) & 255;
        if (b & DOWN_FLAG) o[sel] = (o[sel] + 255) & 255;
        if(tab_key(b,UI_HOME))return false;
        if (b & Y_FLAG) o[sel] = (o[sel] + 10) & 255;
        if (b & X_FLAG) o[sel] = (o[sel] + 246) & 255;
        if (b & B_FLAG)
            return false;
        if (b & A_FLAG) {
            snprintf(ip, len, "%d.%d.%d.%d", o[0], o[1], o[2], o[3]);
            return true;
        }
    }
}

/* ------------------------------------------------------------ settings */

static const int resolutions[][2] = { { 640, 480 }, { 854, 480 }, { 1280, 720 }, { 1920, 1080 } };

static void log_viewer(void)
{
    char *text = (char *)malloc(16384);
    const char *lines[128];
    bool previous = false;
    int first = 0;
    if (!text) { message(ICON_ERROR, "Log unavailable", "Not enough memory for a log snapshot."); return; }
    for (;;) {
        int count = 0, b;
        char *p;
        plat_diagnostics_read(text, 16384, previous);
        p = text;
        while (*p && count < 128) {
            char *end = strchr(p, '\n');
            lines[count++] = p;
            if (!end) break;
            *end = '\0';
            p = end + 1;
        }
        if (first > count - 10) first = count > 10 ? count - 10 : 0;
        if (first < 0) first = 0;
        ui_draw_log(previous ? "Logs - previous run" : "Logs - current run", lines, count, first);
        ui_present();
        b = wait_button();
        if (b & B_FLAG) break;
        if (b & (LEFT_FLAG | RIGHT_FLAG)) { previous = !previous; first = 0; }
        if (b & UP_FLAG) first--;
        if (b & DOWN_FLAG) first++;
        if(tab_key(b,UI_SETTINGS))break;
        if (b & PLAY_FLAG) first += 10;
    }
    free(text);
}

static void calibrate_sticks(void)
{
    int sel=0,stick=0;
    for(;;) {
        struct pad pads[MAX_PADS];int mask=input_poll(pads),port=0;
        while(port<MAX_PADS && !(mask&(1<<port)))port++;
        int *minimum=stick?&cfg.right_min:&cfg.left_min,*maximum=stick?&cfg.right_max:&cfg.left_max;
        char limits[2][32],raw[64],filtered[64];
        snprintf(limits[0],32,"%d%%",*minimum);snprintf(limits[1],32,"%d%%",*maximum);
        int16_t x=0,y=0;
        if(port<MAX_PADS){x=stick?pads[port].rx:pads[port].lx;y=stick?pads[port].ry:pads[port].ly;}
        snprintf(raw,64,port<MAX_PADS?"X %d | Y %d":"No controller",x,y);
        snprintf(filtered,64,"X %d | Y %d",stick_calibrate(x,*minimum,*maximum),stick_calibrate(y,*minimum,*maximum));
        struct ui_setting rows[]={
            {"Stick",stick?"Right":"Left","Choose the stick to calibrate. Menu navigation is unchanged."},
            {"Minimum",limits[0],"Increase until the resting stick reads zero. 0-30%."},
            {"Maximum",limits[1],"Input reaches full output at this travel. 50-100%."},
            {"Raw input",raw,"Live values from the first connected controller."},
            {"Calibrated input",filtered,"Axial calibration preview. Applied when streaming."},
            {"Reset calibration","Reset","Restore both sticks to 0-100%."}};
        int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_ACTION};
        ui_draw_settings_options("Stick calibration",rows,kinds,6,sel);ui_present();
        int b=input_menu_pressed();if(tab_key(b,UI_SETTINGS) || (b&B_FLAG))break;
        if(b&UP_FLAG)sel=(sel+5)%6;if(b&DOWN_FLAG)sel=(sel+1)%6;
        if(b&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            int d=b&LEFT_FLAG?-1:1;
            if(sel==0)stick=!stick;
            if(sel==1){*minimum+=d;if(*minimum<0)*minimum=0;if(*minimum>30)*minimum=30;}
            if(sel==2){*maximum+=d;if(*maximum<50)*maximum=50;if(*maximum>100)*maximum=100;}
            if(sel==5 && (b&A_FLAG)){cfg.left_min=cfg.right_min=0;cfg.left_max=cfg.right_max=100;}
        }
        plat_sleep_ms(16);
    }
}
static void pointer_settings_menu(void)
{
    int selected=0;
    for(;;){
        char speed[32],scroll[32];snprintf(speed,sizeof(speed),"%d%%",cfg.mouse_speed);snprintf(scroll,sizeof(scroll),"%d ms",cfg.mouse_scroll_ms);
        struct ui_setting rows[]={{"Mouse sensitivity",speed,"25-200%. Small movements accumulate instead of being discarded."},
            {"Mouse acceleration",cfg.mouse_acceleration?"On":"Off","Optional extra speed near the edge of the stick."},
            {"Scroll interval",scroll,"50-400 ms per wheel step."},
            {"Quick menu","Back + Start","Opens during streaming. A selects, B resumes. The full exit shortcut keeps priority."},
            {"Remote input","Back + R3","USB keyboard forwarding is suspended while the quick menu or Guide is open."}};
        int kinds[]={UI_OPTION_CYCLE,UI_OPTION_TOGGLE,UI_OPTION_CYCLE,UI_OPTION_INFO,UI_OPTION_INFO};
        ui_draw_settings_options("Remote mouse and keyboard",rows,kinds,5,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+5)%6;if(key&DOWN_FLAG)selected=(selected+1)%6;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)){int d=key&LEFT_FLAG?-1:1;
            if(selected==0){cfg.mouse_speed+=d*25;if(cfg.mouse_speed<25)cfg.mouse_speed=200;if(cfg.mouse_speed>200)cfg.mouse_speed=25;}
            if(selected==1)cfg.mouse_acceleration=!cfg.mouse_acceleration;
            if(selected==2){cfg.mouse_scroll_ms+=d*50;if(cfg.mouse_scroll_ms<50)cfg.mouse_scroll_ms=400;if(cfg.mouse_scroll_ms>400)cfg.mouse_scroll_ms=50;}
        }
    }
}
static void power_menu(bool restart)
{
    if(!plat_power_available())return;
    const char *title=restart?"Restart console":"Shut down console";
    struct ui_setting rows[]={{"Cancel","Back","Return without changing console power."},
        {"Confirm",restart?"Restart":"Shut down","Save settings and perform the selected power action."}};
    int kinds[]={UI_OPTION_ACTION,UI_OPTION_ACTION},sel=0;
    for(;;) {
        ui_draw_settings_options(title,rows,kinds,2,sel);ui_present();int b=wait_button();
        if(b&B_FLAG)return;if(b&(UP_FLAG|DOWN_FLAG))sel=!sel;
        if(b&A_FLAG){if(!sel)return;break;}
    }
    discovery_pause();
    if(!plat_power_available())return;
    if(!config_save(&cfg)){message(ICON_ERROR,"Settings not saved","Power action cancelled. Check storage and try again.");return;}
    if(!plat_power_action(restart))message(ICON_ERROR,"Power action unavailable","The console did not accept this action.");
}

/* Controller editor also works without a signed-in user or a USB keyboard.
 * The XDK keyboard is preferred when available; cancellation leaves the name. */
static bool edit_profile_name(char name[CONFIG_PROFILE_NAME_BYTES])
{
#ifdef _XBOX
    int result=plat_edit_profile_name(name,CONFIG_PROFILE_NAME_BYTES);
    if(result>=0)return result!=0;
#endif
    static const char alphabet[]=" ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.";
    char edited[CONFIG_PROFILE_NAME_BYTES];snprintf(edited,sizeof(edited),"%s",name);
    /* Existing UTF-8 names remain intact if cancelled. The fallback edits ASCII. */
    for(int i=0;edited[i];i++)if((unsigned char)edited[i]>=128)edited[i]='_';
    int cursor=0;
    for(;;) {
        char position[100];snprintf(position,sizeof(position),"%s | %d",edited,cursor+1);
        struct ui_setting rows[]={{"Name",position,"D-pad: position / character. X deletes; Y inserts a space. A saves; B cancels."}};
        ui_draw_settings_page("Rename profile",rows,1,0);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&A_FLAG){if(config_profile_name_valid(edited)){strcpy(name,edited);return true;}continue;}
        int n=(int)strlen(edited);
        if(key&LEFT_FLAG)cursor=cursor>0?cursor-1:0;
        if(key&RIGHT_FLAG)cursor=cursor<n?cursor+1:n;
        if((key&X_FLAG) && cursor<n)memmove(edited+cursor,edited+cursor+1,n-cursor);
        if((key&Y_FLAG) && n<CONFIG_PROFILE_NAME_BYTES-1){memmove(edited+cursor+1,edited+cursor,n-cursor+1);edited[cursor]=' ';}
        if(key&(UP_FLAG|DOWN_FLAG)) {
            n=(int)strlen(edited);if(cursor==n){if(n>=CONFIG_PROFILE_NAME_BYTES-1)continue;edited[n]=' ';edited[n+1]=0;}
            const char *at=strchr(alphabet,edited[cursor]);int pos=at?(int)(at-alphabet):0;
            edited[cursor]=alphabet[(pos+((key&UP_FLAG)?1:(int)sizeof(alphabet)-2))%((int)sizeof(alphabet)-1)];
        }
    }
}
static void settings_menu(void);
static bool confirm_action(const char *title,const char *text,const char *action)
{
    /* Append one modal to the current scene. No background input is dispatched. */
    ui_draw_confirm(title,text,action);ui_present();
    for(;;){int key=wait_button();if(key&B_FLAG)return false;if(key&A_FLAG)return true;}
}
#ifdef _XBOX
static void choose_wallpaper(void);
#else
static void choose_wallpaper(void){message(ICON_INFO,"Choose wallpaper","Copy home-wallpaper.png to MoonX360 storage.");}
#endif
static void appearance_menu(void)
{
    static const char *backgrounds[]={"MoonX360","Midnight","Solid graphite","Custom wallpaper"};
    static const char *accents[]={"Xbox green","Ocean blue","Warm amber","Soft violet"};
    int selected=0,location=ui_location_enter("Customize Home");
    for(;;) {
        char volume[16];snprintf(volume,sizeof(volume),"%d%%",cfg.menu_volume);
        struct ui_setting rows[]={
            {"Background",backgrounds[cfg.ui_background],"Select an image with Choose wallpaper, or copy home-wallpaper.png to storage."},
            {"Accent color",accents[cfg.ui_accent],"Changes focus, the app symbol and the streaming panel. Launcher icon stays green."},
            {"Reduce Motion",cfg.ui_motion?"Off":"On","On uses immediate focus changes and wallpaper replacement."},
            {"Menu sounds",cfg.menu_sounds?"On":"Off","Short sounds for menu navigation and actions."},
            {"Menu volume",volume,"Independent of streaming audio volume."},
            {"Reset appearance","Reset","Restore the original geometric background and green accent."},
            {"Choose wallpaper","Browse","Select a PNG or JPEG image from local storage."}};
        const int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE,UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_CYCLE,UI_OPTION_ACTION,UI_OPTION_OPEN};
        ui_draw_settings_options("Customize Home",rows,kinds,7,selected);ui_present();
        int key=wait_button();if(key&B_FLAG)break;
        if(key&UP_FLAG)selected=(selected+6)%7;
        if(key&DOWN_FLAG)selected=(selected+1)%7;
        if(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)) {
            int direction=(key&LEFT_FLAG)?-1:1;
            if(selected==0)cfg.ui_background=(cfg.ui_background+direction+4)%4;
            if(selected==1)cfg.ui_accent=(cfg.ui_accent+direction+4)%4;
            if(selected==2)cfg.ui_motion=!cfg.ui_motion;
            if(selected==3)cfg.menu_sounds=!cfg.menu_sounds;
            if(selected==4){cfg.menu_volume+=direction*10;if(cfg.menu_volume<0)cfg.menu_volume=100;if(cfg.menu_volume>100)cfg.menu_volume=0;}
            if(selected==6 && (key&A_FLAG))choose_wallpaper();
            if(selected==5 && (key&A_FLAG)){cfg.ui_background=0;cfg.ui_accent=0;cfg.ui_motion=true;cfg.menu_sounds=true;cfg.menu_volume=18;}
            ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
#ifdef _XBOX
            audio_menu_configure(cfg.menu_sounds,cfg.menu_volume);
#endif
        }
    }
    ui_location_restore(location);
}

static void overlay_options_menu(void)
{
    static const char *menus[]={"Compact","Sidebar"};
    static const char *indicators[]={"Compact","Text only","Hidden"};
    int selected=0,location=ui_location_enter("Streaming interface");
    for(;;) {
        struct ui_setting rows[]={
            {"Mouse indicator",indicators[cfg.mouse_hud],"Compact badge, text without background, or hidden. Applied next session."},
            {"Quick menu style",menus[cfg.stream_menu_style],"Compact uses fewer pixels. Sidebar keeps the larger layout. Applied next session."}};
        const int kinds[]={UI_OPTION_CYCLE,UI_OPTION_CYCLE};
        ui_draw_settings_options("Streaming interface",rows,kinds,2,selected);ui_present();
        int key=wait_button();if(key&B_FLAG)break;
        if(key&(UP_FLAG|DOWN_FLAG))selected=!selected;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            int direction=key&LEFT_FLAG?-1:1;
            if(!selected)cfg.mouse_hud=(cfg.mouse_hud+direction+3)%3;
            else cfg.stream_menu_style=(cfg.stream_menu_style+direction+2)%2;
        }
    }
    ui_location_restore(location);
}
static void maintenance_menu(int selected)
{
    if(selected && !plat_restart_available())return;
    const char *title=selected?"Restart app?":"Reset app settings?";
    struct ui_setting confirmation[]={{"Cancel","Back","Return without changing settings."},
        {"Confirm",selected?"Restart app":"Reset app settings",selected?
        "Save preferences and reopen this app. Does not restart the Xbox.":
        "Reset preferences; keep saved PCs, pairing and named profiles."}};
    const int kinds[]={UI_OPTION_ACTION,UI_OPTION_ACTION};
    int confirm=0;
    for(;;) {
        ui_draw_settings_options(title,confirmation,kinds,2,confirm);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&(UP_FLAG|DOWN_FLAG))confirm=!confirm;
        if(key&A_FLAG){if(!confirm)return;break;}
    }
    if(!selected) {
        if(!config_reset_preferences(&cfg)){message(ICON_ERROR,"Settings not reset","Could not save preferences. Existing settings were preserved.");return;}
        ui_set_language(cfg.language);ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);
        ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);ui_set_exit_shortcut(cfg.quit_combo);
        plat_diagnostics_configure(cfg.diagnostic_log);
        message(ICON_CHECK,"Settings reset","Saved PCs, pairing and named profiles were kept.");
    } else {
        if(!config_save(&cfg)){message(ICON_ERROR,"Restart cancelled","Could not save preferences. Existing settings were preserved.");return;}
        if(!plat_restart_app())message(ICON_ERROR,"Restart unavailable","Could not reopen the current executable.");
    }
}

static void settings_menu(void)
{
    bool stream_page=settings_initial_group==SETTINGS_STREAM;
    int page=stream_page?MENU_STREAM:MENU_SETTINGS;
    if(!stream_page && settings_initial_group>=0)
        for(int i=0;i<MENU_COUNT;i++)if(settings_pages[i].parent==MENU_SETTINGS && settings_pages[i].category==settings_initial_group){page=i;break;}
    int focus[MENU_COUNT]={0},tokens[MENU_COUNT];
    for(int t=0;t<MENU_COUNT;t++)tokens[t]=-1;
    settings_initial_group=-1;
    settings_navigation_page=stream_page?UI_STREAM:UI_SETTINGS;
    ui_set_settings_context(settings_navigation_page,settings_pages[page].category);
    int location=ui_location_enter(stream_page?"Stream Settings":"Client Settings");
    if(page!=MENU_STREAM && page!=MENU_SETTINGS)tokens[page]=ui_location_enter(settings_pages[page].title);
    for (;;) {
        if(navigation_pending>=0)break;
        ui_set_settings_context(settings_navigation_page,settings_pages[page].category);
        int sel=focus[page];
        static const char *labels[SET_COUNT] = {
            "Video resolution", "Frames per second (FPS)", "Video bitrate (Mbps)", "Fast decode", "Renderer", "V-Sync (+~10 ms delay)",
            "Optimize game settings", "Play audio on PC", "Decoder benchmark",
            "Stream Profile", "Disconnect shortcut", "Calibrate sticks", "Save session report",
            "RTP packet size",
            "On-screen statistics", "Diagnostic capture", "View logs", "H.264 slices", "Bitrate comparisons",
            "Image quality", "Record session history", "Recent sessions", "Performance analysis",
            "Find PCs automatically (mDNS)", "UI resources", "Recovery information", "Network diagnostics",
            "Streaming recommendations", "Detected video output", "App resolution", "Interface layout", "Language", "CPU layout", "Decode workers", "Restart Xbox", "Shut down Xbox", "Profile management", "Xbox audio output", "Remote mouse and keyboard", "Save profile", "Launch coverage", "Latency diagnostics", "Periodic picture refresh", "UI safe area", "CRT Interlace Clarity (Experimental)", "CRT TV app layout", "Restore previous app display", "Refresh smoothing", "Smoothing strength", "Tear limit", "Video decoder",
        };
        static const char *helps[SET_COUNT] = {
            "Requested host resolution. Compare measured decode and queue time on hardware; lower resolution alone does not guarantee better performance.",
            "24, 30, 40, 50 or 60 FPS requested from the host, without interpolation. Smooth defaults to 60 FPS. "
            "Higher rates cost more decode time; rates that do not divide the 60 Hz display may look uneven.",
            "Requested bitrate: 1-70 Mbps. Changing it keeps the current decoder and image settings, then selects Custom. Applies next connection.",
            "On skips H.264 deblocking for speed. Off retains automatic partial recovery under overload. Changing it selects Custom. Next connection.",
            "GPU: the Xenos GPU converts and scales each frame (fastest). CPU modes are fallbacks if "
            "the GPU path misbehaves.",
            "Waits for the TV's refresh so the picture does not tear. Costs about 10 ms of delay. Off shows pictures sooner and may tear.",
            "Sends the standard GameStream sops=1 optimization request. Resolution/FPS use mode=WxHxFPS; host support determines game/display changes.",
            "Also play the game's audio on the host PC's speakers.",
            "Decodes the recording of your first stream with and without the console's vector "
            "unit and shows the time per frame. Takes about a minute.",
            "Applies on the next connection.",
            "Hold for 2 seconds on one controller. L3/R3 mean clicking the sticks. "
            "The full shortcut is handled locally; the app keeps running on the PC.",
            "Filters small stick movements during streaming and rescales the remaining range. "
            "0% preserves the original input. Does not affect menu navigation.",
            "Saves last-session.txt in the moonlight folder after the stream stops. "
            "No disk writes or extra drawing while streaming; overwrites the previous report.",
            "1024 bytes is the default. Larger packets reduce packet count but may fragment on some networks. Existing saved values are kept until changed.",
            "Shows measured FPS, local drops, decode/render time, RTT, host processing, video payload and queues. "
            "Text updates once per second; one extra GPU quad per shown frame. Off avoids this cost. Applies next stream. "
            "Frame gaps are not packet loss; payload Mbps is not total link bandwidth.",
            "Keeps a bounded log in RAM. Saves connection checkpoints and flushes logs after stopping/failure. "
            "Sudden crashes may lose unsaved RAM lines; saved checkpoints remain. Off by default.",
            "Browse current and previous logs. Left/Right: source. Up/Down: lines. Start: ten lines. LB/RB: tabs. "
            "This is not a kernel crash dump.",
            "Next connection only: Auto uses 8 slices for 720p60, 12 for 1080p60. "
            "Overrides 8/12/16 are diagnostic requests, not guaranteed speedups. Decode workers: 3 or 4 in Decoder settings; rebuild FFmpeg when updating this version.",
            "Next session only. 720p: 10/15/18/25 Mbps; 1080p: 12/16/20/25 Mbps. "
            "Changes the next session bitrate, not a network speed test. Compare queues, recovery, decode p99 and shown FPS.",
            "GPU image processing, separate from the H.264 filter. Quality keeps smoothing; Auto Quality may use Fast after measurement. Changing it keeps Fast Decode and selects Custom. Next connection.",
            "Keep up to 32 small summaries on this console (16 KiB file). Old duplicates are discarded first. Written after stop, never during streaming. Off preserves existing history.",
            "Browse recent sessions for this console, including host, game, quality and measured results.",
            "Advice from measured sessions. Apply explicitly selects Standard / 720p30 / 12 Mbps for the next connection. Missing metrics remain unavailable.",
            "Discover GameStream hosts on the LAN using _nvstream._tcp.local. Cached hosts remain available. No subnet scan. Paused outside Home.",
            "Show actual UI resource usage.",
            "Current automatic H.264 recovery and latest-frame behavior. This page does not change decoder, queue or recovery policy.",
            "Last stopped session: H.264 payload, decode queue age, drops, RTT and Moonlight FEC counters. Exact packet loss remains unavailable.",
            "Recommendations separate RTP/FEC reconstruction pressure, decoder overload and frequent-refresh risk. No automatic reconnect or mid-game parameter changes. Applies after sustained evidence.",
            "Physical output detected from the console. HDMI/VGA/component output mode is configured in the Xbox dashboard.",
            "Rendering resolution: Auto, widescreen 480p, 720p, 1080p or 640x480 (4:3). Applies after restarting the app; the console scales it to the physical output. It does not change the cable mode.",
            "Interface and stream HUD layout: 16:9 or 4:3. Choose 4:3 with 640x480 to use the whole VGA screen. Applies after restarting the app; video keeps its own aspect ratio.",
            "Menu language: English, Spanish or Brazilian Portuguese. Host/game names and diagnostic logs are kept as received.",
            "Balanced moves audio and input to HW0; Legacy keeps them on HW5 with presentation. Both keep the patched workers on HW1,2,4[,3]; Legacy does not restore the old worker map. Next connection; compare on hardware.",
            "Four workers is the default. Three workers use one per physical core after rebuilding FFmpeg. More workers are not automatically faster. Next connection.",
            "Restart the console after a confirmation. No action is sent to the PC.",
            "Shut down the console after a confirmation. No action is sent to the PC.",
            "Use, edit, rename or delete profiles from Stream Profile.",
            "Stereo by default. 5.1 requires a configured surround output; unavailable outputs use stereo.",
            "Back + R3: mouse mode. Left stick moves; A/B click; right stick scrolls. USB keyboard forwards only during streaming.",
            "Save effective stream, decoder, presentation and audio parameters as a new named profile.",
            "Cover time after first decoded frame. This timer does not detect game readiness.",
            "Last stopped session: local input, network, decode, presentation and audio timing. Enable Diagnostic capture for a bounded 45-second report.",
            "Optional IDR refresh: Off, 0.125, 0.25, 1-10, 15, 20, 30, 45 or 60 seconds. Automatic error recovery stays active. Applies next stream.",
            "0-10% margin per edge for menus and HUDs only. Gameplay is not cropped. App restart required.",
            "Optional vertical luma filter for measured 480i output and SD streams. No temporal IDR smoothing. May soften fine detail; compare on the TV. Falls back when unavailable.",
            "Offer 4:3 UI, 640x480 app target and 5% UI margin. Saves previous app display settings. Requires app restart; never changes console video timing.",
            "Restore only the app target, layout and UI margin saved before CRT setup. Other preferences remain unchanged. App restart required.",
            "Off by default. GPU Smooth (Experimental) mixes two raw YUV pictures for two presentations after a selected decoded IDR. Cached pipeline and an extra YUV slot are required. Failure bypasses to Fast. Check smoothing-session.txt for actual blended Present calls. Next session.",
            "Low uses at most 10% then 4% previous picture; Medium at most 15% then 7%. Motion/difference gates may bypass. This heuristic cannot guarantee clean history. Does not change refresh frequency. Next session.",
            "Lower means fewer tears but more delay: 30 adds about 10 ms, 90 almost nothing. Off never waits and tears often.",
            "H.264 is decoded by the Xbox 360 GPU (the CPU only parses the stream). There is no software fallback.",
        };
        char val[SET_COUNT][128];
        snprintf(val[SET_REFRESH_SMOOTHING],128,"%s",cfg.refresh_smoothing?"GPU Smooth (Experimental)":"Off");
        snprintf(val[SET_SMOOTHING_STRENGTH],128,"%s",cfg.smoothing_strength?"Medium":"Low");
        snprintf(val[SET_UI_SAFE_AREA],128,"%d%% / edge",cfg.ui_safe_area);
        snprintf(val[SET_CRT_CLARITY],128,"%s",cfg.crt_clarity?"On":"Off");
        snprintf(val[SET_CRT_SETUP],128,"Confirm...");
        snprintf(val[SET_CRT_RESTORE],128,"%s",cfg.crt_display_backup?"Confirm...":"No backup");
        snprintf(val[SET_REMOTE_INPUT],48,"%s","Back + R3");
        snprintf(val[SET_AUDIO_MODE],48,"%s",cfg.audio_mode?"5.1":"Stereo");
        snprintf(val[SET_USER_PROFILES],48,"Manage");
        snprintf(val[SET_SAVE_PROFILE],48,"Save");
        snprintf(val[SET_LAUNCH_COVER],48,"%d s",cfg.launch_cover_ms/1000);
        if(cfg.refresh_interval_ms==125)snprintf(val[SET_REFRESH_INTERVAL],48,"0.125 s");
        else if(cfg.refresh_interval_ms==250)snprintf(val[SET_REFRESH_INTERVAL],48,"0.25 s");
        else if(cfg.refresh_interval_ms)snprintf(val[SET_REFRESH_INTERVAL],48,"%d s",cfg.refresh_interval_ms/1000);
        else snprintf(val[SET_REFRESH_INTERVAL],48,"Off");
        struct ui_setting rows[SET_COUNT];
        int map[SET_COUNT],children[SET_COUNT],kinds[SET_COUNT];   /* row -> setting id and interaction */
        int b, i, n = 0, res = 0;

        for (i = 0; i < 4; i++)
            if (resolutions[i][0] == cfg.width && resolutions[i][1] == cfg.height)
                res = i;
        snprintf(val[SET_RES], 48, "%dx%d", cfg.width, cfg.height);
        snprintf(val[SET_FPS], 48, "%d FPS", cfg.fps);
        snprintf(val[SET_BITRATE], 48, "%d Mbps", cfg.bitrate_kbps / 1000);
        struct stream_options effective;
        config_profile_capture(&effective,&cfg);
        char profile_summary[192];
        bool experimental=config_video_preset(&cfg)==CONFIG_PROFILE_1080_SMOOTH;
        snprintf(profile_summary,sizeof(profile_summary),"%dx%d | %d FPS | %.1f Mbps%s%s",cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps/1000.0,
            experimental?". ":"",experimental?ui_translate("Experimental: performance may drop on Xbox 360."):"");
#ifndef XDK_H264_REFERENCE_MODE
#define XDK_H264_REFERENCE_MODE 0
#endif
        snprintf(val[SET_FAST],48,"%s",fast_decode_name(XDK_H264_REFERENCE_MODE==1?0:effective.fast_decode));
        snprintf(val[SET_RENDERER], 48, "%s", cfg.renderer == RENDERER_GPU ? "GPU" :
                 cfg.renderer == RENDERER_CPU ? "CPU" : "CPU + colour matrix");
        snprintf(val[SET_DECODER_INFO], 48, "GPU (hardware accelerated)");
        snprintf(val[SET_VSYNC], 48, "%s", cfg.vsync ? "On" : "Off");
        snprintf(val[SET_TEAR_LIMIT], 48, cfg.tear_limit ? "%d %%" : "Off", cfg.tear_limit);
        snprintf(val[SET_SOPS], 48, "%s", cfg.sops ? "On" : "Off");
        snprintf(val[SET_AUDIO], 48, "%s", cfg.local_audio ? "On" : "Off");
        snprintf(val[SET_BENCH],48,"Run test");
        snprintf(val[SET_EXIT], 48, "%s", cfg.quit_combo == 1 ? "Back+Start+LB+RB" : "LB+RB+L3+R3");
        snprintf(val[SET_DEADZONE], 48, "L %d-%d%% | R %d-%d%%", cfg.left_min,cfg.left_max,cfg.right_min,cfg.right_max);
        snprintf(val[SET_ADAPTIVE],48,"%s",cfg.adaptive_quality?"Recommendations":"Off");
        char display_info[128];plat_display_info(display_info,sizeof(display_info));
        snprintf(val[SET_DISPLAY_INFO],48,"%s",display_info);
        static const char *display_modes[]={"Auto","480p","720p","1080p","640x480 (4:3)"};
        snprintf(val[SET_DISPLAY_MODE],48,"%s",display_modes[cfg.display_mode]);
        snprintf(val[SET_UI_LAYOUT],48,"%s",cfg.ui_layout?"4:3":"16:9");
        static const char *language_names[]={"English","Spanish","Portuguese (Brazil)"};
        snprintf(val[SET_LANGUAGE],48,"%s",language_names[cfg.language]);
        snprintf(val[SET_CPU_LAYOUT],48,"%s",cfg.thread_layout?"Balanced":"Legacy");
        snprintf(val[SET_WORKERS],48,"%d",cfg.decode_workers);
        snprintf(val[SET_RESTART],48,"%s",plat_power_available()?"Confirm...":"Unavailable");
        snprintf(val[SET_SHUTDOWN],48,"%s",plat_power_available()?"Confirm...":"Unavailable");
        snprintf(val[SET_REPORT], 48, "%s", cfg.session_report ? "On" : "Off");
        snprintf(val[SET_PACKET], 48, "%d bytes", cfg.packet_size);
        static const char *overlay_names[]={"Off","Basic","Detailed","Developer"};
        snprintf(val[SET_OVERLAY],48,"%s",overlay_names[config_overlay_mode(&cfg)]);
        snprintf(val[SET_IMAGE_QUALITY],48,"%s",effective.image_quality==1?"Fast":effective.image_quality==2?"Quality":"Auto Quality");
        snprintf(val[SET_HISTORY],48,"%s",cfg.history_enabled?"On":"Off");
        snprintf(val[SET_HISTORY_VIEW],48,ui_translate("%d sessions"),session_history.count);
        snprintf(val[SET_ADVISOR],48,"View analysis");
        snprintf(val[SET_NETWORK_INFO],48,"View metrics");
        snprintf(val[SET_LATENCY_INFO],48,"View last session");
        snprintf(val[SET_MDNS],48,"%s",cfg.mdns_discovery?"On":"Off");
        snprintf(val[SET_MEMORY],48,"View usage");
        snprintf(val[SET_RECOVERY_INFO],48,"Automatic (current)");
        snprintf(val[SET_LOG_CAPTURE], 48, "%s", cfg.diagnostic_log ? "On" : "Off");
        snprintf(val[SET_LOG_VIEW],48,"View logs");
        snprintf(val[SET_TEST_BITRATE], 48, "%d Mbps", cfg.bitrate_kbps/1000);
        if (cfg.slice_count) snprintf(val[SET_SLICES], 48, "%d", cfg.slice_count);
        else snprintf(val[SET_SLICES], 48, "Auto");

        for (i = 0; i < SETTINGS_ENTRY_COUNT; i++) {
            const struct settings_menu_entry *entry=settings_entries+i;
            if(entry->page!=page)continue;
            int id=entry->setting;
            if(id==SET_TEAR_LIMIT && cfg.vsync)continue;
            if(id<0) {
                int child=entry->child;
#ifndef _XBOX
                if(child==MENU_AURORA || child==MENU_ARTWORK_CACHE)continue;
#endif
                rows[n].label=settings_pages[child].title;rows[n].value="Open";rows[n].help=settings_pages[child].help;
                kinds[n]=(child==MENU_RESTART_APP || child==MENU_RESET_APP)?UI_OPTION_ACTION:UI_OPTION_OPEN;
                if(child==MENU_RESTART_APP)rows[n].value=plat_restart_available()?"Confirm...":"Unavailable";
                if(child==MENU_RESET_APP)rows[n].value="Confirm...";
                map[n]=-1;children[n++]=child;continue;
            }
            if (id == SET_RENDERER && !plat_has_renderer_choice())
                continue;
            if (id == SET_BENCH && !plat_benchmark_available())
                continue;
            if ((id == SET_OVERLAY || id == SET_LOG_CAPTURE || id == SET_LOG_VIEW) && !plat_has_diagnostics())
                continue;
            rows[n].label = labels[id];
            rows[n].value = id==SET_DISPLAY_INFO?display_info:val[id];
            rows[n].help = helps[id];
            kinds[n]=settings_kind(id);children[n]=-1;map[n++] = id;
        }

        if(sel>=n)sel=focus[page]=n-1;
        ui_draw_settings_options(settings_pages[page].title,rows,kinds,n,sel);
        ui_present();
        b = wait_button();
        if(navigation_pending>=0 || tab_key(b,settings_navigation_page))break;
        if (b & UP_FLAG) focus[page]=(sel+n-1)%n;
        if (b & DOWN_FLAG) focus[page]=(sel+1)%n;
        if (b & B_FLAG) {
            if(settings_pages[page].parent<0)break;
            if(tokens[page]>=0)ui_location_restore(tokens[page]);
            tokens[page]=-1;page=settings_pages[page].parent;continue;
        }
        if(page==MENU_APPEARANCE_SCREEN && (b&X_FLAG)){appearance_menu();continue;}
        if(page==MENU_HISTORY && (b&X_FLAG)) {
            ui_location_restore(tokens[page]);
            int branch=ui_location_enter("Appearance and display");
            ui_set_settings_context(UI_SETTINGS,SETTINGS_APPEARANCE);
            overlay_options_menu();ui_location_restore(branch);
            tokens[page]=ui_location_enter(settings_pages[page].title);continue;
        }
        if((b&(A_FLAG|PLAY_FLAG)) && children[sel]>=0) {
            int child=children[sel];
            int branch=ui_location_enter(settings_pages[child].title);
            switch(child) {
            case MENU_CONNECTION_TEST:
                if(!cfg.host[0]){message(ICON_INFO,"Connection test","No PC selected. Open a PC on Home first.");break;}
                refresh_server();
                if(server_ok)message(ICON_CHECK,"Connection test",server.paired?"The PC answers and is paired.":"The PC answers, but this console is not paired yet.");
                else message(ICON_ERROR,"Connection test",server_error[0]?server_error:"The PC does not answer.");
                break;
            case MENU_ABOUT_INFO:message(ICON_INFO,"MoonX360 GPU v0.1 beta","MoonX360 / Xbox 360. Based on Xenonlight and Moonlight (GPLv3). Components: FFmpeg, mbedTLS, Opus, ENet, nanors and stb. Inter Regular/Semibold: SIL Open Font License. Full licenses are included in the release package and source tree.");break;
            case MENU_APPEARANCE:appearance_menu();break;
            case MENU_STREAM_UI:overlay_options_menu();break;
            case MENU_RESTART_APP:maintenance_menu(1);break;
            case MENU_RESET_APP:maintenance_menu(0);break;
#ifdef _XBOX
            case MENU_AURORA:aurora_integration_menu();break;
            case MENU_ARTWORK_CACHE:artwork_cache_menu();break;
#endif
            default:tokens[child]=branch;page=child;continue;
            }
            ui_location_restore(branch);continue;
        }
        if (map[sel]>=0 && (b & (LEFT_FLAG | RIGHT_FLAG | A_FLAG))) {
            int d = (b & LEFT_FLAG) ? -1 : 1;
            int branch=ui_location_enter(NULL);
            switch(map[sel]) {
            case SET_RES:case SET_FPS:case SET_BITRATE:case SET_FAST:case SET_RENDERER:case SET_VSYNC:case SET_SOPS:case SET_AUDIO:case SET_AUDIO_MODE:
            case SET_PACKET:case SET_SLICES:case SET_IMAGE_QUALITY:case SET_ADAPTIVE:case SET_CPU_LAYOUT:case SET_WORKERS:case SET_TEST_BITRATE:
                config_customize_stream(&cfg);break;
            }
            switch (map[sel]) {
            case SET_REMOTE_INPUT:if(b&A_FLAG)pointer_settings_menu();break;
            case SET_NETWORK_INFO:if(b&A_FLAG)network_diagnostics_menu();break;
            case SET_LATENCY_INFO:if(b&A_FLAG)latency_diagnostics_menu();break;
            case SET_MDNS:cfg.mdns_discovery=!cfg.mdns_discovery;break;
            case SET_MEMORY:if(b&A_FLAG)ui_memory_menu();break;
            case SET_RECOVERY_INFO:break;
            case SET_OVERLAY: cfg.overlay_mode=(config_overlay_mode(&cfg)+d+4)%4;cfg.stats_overlay=cfg.overlay_mode!=0;break;
            case SET_IMAGE_QUALITY:config_customize_stream(&cfg);cfg.image_quality=(cfg.image_quality+d+3)%3;break;
            case SET_HISTORY:cfg.history_enabled=!cfg.history_enabled;break;
            case SET_HISTORY_VIEW:if(b&A_FLAG)history_menu();break;
            case SET_ADVISOR:if(b&A_FLAG)advisor_menu();break;
            case SET_LOG_CAPTURE:
                cfg.diagnostic_log = !cfg.diagnostic_log;
                plat_diagnostics_configure(cfg.diagnostic_log);
                break;
            case SET_LOG_VIEW:
                if (b & A_FLAG) log_viewer();
                break;
            case SET_PACKET: {
                static const int sizes[] = { 1024, 1200, 1392 };
                int packet = -1, j;
                for (j = 0; j < 3; j++) if (cfg.packet_size == sizes[j]) packet = j;
                packet = packet < 0 ? (d > 0 ? 0 : 2) : (packet + d + 3) % 3;
                cfg.packet_size = sizes[packet];
                break;
            }
            case SET_LAUNCH_COVER:
                if(b&A_FLAG)launch_defaults_menu();
                else {
                    struct config next=cfg;
                    next.launch_cover_ms=((cfg.launch_cover_ms/1000+d+11)%11)*1000;
                    if(config_save(&next))cfg=next;
                    else message(ICON_ERROR,"Settings not saved","Could not save settings. Current selection was preserved.");
                }
                break;
            case SET_EXIT: cfg.quit_combo = !cfg.quit_combo; break;
            case SET_DEADZONE:if(b&A_FLAG)calibrate_sticks();break;
            case SET_ADAPTIVE:cfg.adaptive_quality=!cfg.adaptive_quality;break;
            case SET_REFRESH_SMOOTHING:config_customize_stream(&cfg);cfg.refresh_smoothing=!cfg.refresh_smoothing;break;
            case SET_SMOOTHING_STRENGTH:cfg.smoothing_strength=!cfg.smoothing_strength;break;
            case SET_REFRESH_INTERVAL:{
                cfg.refresh_interval_ms=config_cycle_refresh_interval(cfg.refresh_interval_ms,d);break;
            }
            case SET_UI_SAFE_AREA:cfg.ui_safe_area=(cfg.ui_safe_area+d+11)%11;break;
            case SET_CRT_CLARITY:cfg.crt_clarity=!cfg.crt_clarity;break;
            case SET_CRT_SETUP:case SET_CRT_RESTORE:if(b&A_FLAG) {
                bool restore=map[sel]==SET_CRT_RESTORE;
                if(confirm_action(restore?"Restore app display?":"CRT TV app layout?",
                    "This changes only the app render target, interface layout and UI margin. App restart required. Physical component output must be 480i, TV 16:9 mode Off.",restore?"Restore":"Use CRT layout")) {
                    if(!config_crt_display_commit(&cfg,!restore))message(ICON_ERROR,"Display settings not saved","Current app display settings were preserved.");
                }
                break;
            }
            case SET_DISPLAY_INFO:break;
            case SET_DISPLAY_MODE:cfg.display_mode=(cfg.display_mode+d+5)%5;break;
            case SET_UI_LAYOUT:cfg.ui_layout=!cfg.ui_layout;break;
            case SET_LANGUAGE:cfg.language=(cfg.language+d+CONFIG_LANGUAGE_COUNT)%CONFIG_LANGUAGE_COUNT;ui_set_language(cfg.language);break;
            case SET_CPU_LAYOUT:cfg.thread_layout=!cfg.thread_layout;break;
            case SET_WORKERS:cfg.decode_workers=cfg.decode_workers==3?4:3;break;
            case SET_RESTART:case SET_SHUTDOWN:if((b&A_FLAG) && plat_power_available())power_menu(map[sel]==SET_RESTART);break;
            case SET_REPORT: cfg.session_report = !cfg.session_report; break;
            case SET_RES:
                res = (res + d + 4) % 4;
                config_customize_stream(&cfg);
                cfg.width = resolutions[res][0];
                cfg.height = resolutions[res][1];
                break;
            case SET_FPS: config_customize_stream(&cfg);cfg.fps = config_cycle_fps(cfg.fps, d); break;
            case SET_BITRATE:
                config_customize_stream(&cfg);
                cfg.bitrate_kbps = config_step_bitrate(cfg.bitrate_kbps, d);
                break;
            case SET_TEST_BITRATE: config_customize_stream(&cfg);cfg.bitrate_kbps = config_test_bitrate(&cfg,d); break;
            case SET_SLICES: cfg.slice_count = config_cycle_slices(cfg.slice_count, d); break;
            case SET_FAST: config_customize_stream(&cfg);cfg.fast_decode = !cfg.fast_decode; break;
            case SET_RENDERER: cfg.renderer = (cfg.renderer + d + RENDERER_COUNT) % RENDERER_COUNT; break;
            case SET_VSYNC: cfg.vsync = !cfg.vsync; break;
            case SET_TEAR_LIMIT: {static const int steps[]={30,60,90,0};int k=0;for(int j=0;j<4;j++)if(cfg.tear_limit==steps[j])k=j;cfg.tear_limit=steps[(k+d+4)%4];break;}
            case SET_SOPS: cfg.sops = !cfg.sops; break;
            case SET_AUDIO_MODE: cfg.audio_mode=!cfg.audio_mode; break;
            case SET_AUDIO: cfg.local_audio = !cfg.local_audio; break;
            case SET_BENCH:
                if (b & A_FLAG)
                    plat_run_benchmark();
                break;
            }
            ui_location_restore(branch);
        }
    }
    if (!config_save(&cfg))
        message(ICON_INFO, "Settings kept for this session", "Couldn't save moonlight.ini. Check that the app folder is writable.");
    ui_set_exit_shortcut(cfg.quit_combo);
    ui_location_restore(location);
    settings_navigation_page=-1;ui_set_settings_context(-1,-1);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
}

/* ------------------------------------------------------------ pairing */

struct pair_job {
    char pin[5];
    bool ok;
};

static void *pair_task(void *arg)
{
    struct pair_job *j = (struct pair_job *)arg;
    j->ok = gs_pair(&server, j->pin);
    return NULL;
}

static void draw_pair(void *ctx, uint32_t t)
{
    struct pair_job *j = (struct pair_job *)ctx;
#ifdef _XBOX
    if(launch_active()){launch_set_status(plat_atomic_load(&task_cancel)?LAUNCH_CANCELLING:LAUNCH_PAIRING);return;}
#endif
    struct ui_host h = host_view();
    if(plat_atomic_load(&task_cancel))ui_draw_busy("Pairing","Cancelling...",t);
    else ui_draw_pair(&h, j->pin, t);
}

static void do_pair(void)
{
    struct pair_job job;
    unsigned char r[4];
    int i;

    crypto_random(r, sizeof(r));
    for (i = 0; i < 4; i++)
        job.pin[i] = (char)('0' + r[i] % 10);
    job.pin[4] = '\0';
#ifdef _XBOX
    if(launch_active())memcpy(job.pin,launch_pair_pin,sizeof(job.pin));
#endif
    job.ok = false;

    task_state(HOST_PAIRING);task_limit_ms=300000;
    run_task(pair_task, &job, draw_pair, &job);
    if(task_was_cancelled)return;
#ifdef _XBOX
    if(launch_active()){if(job.ok)return;launch_end();}
#endif
    if (job.ok)
        message(ICON_CHECK,"Paired","This PC recognizes the console. App launch and input depend on this client's permissions on the PC.");
    else
        message(ICON_ERROR, "Pairing failed", gs_error());
}

/* ------------------------------------------------------------ streaming */

static volatile bool connection_terminated;
static bool stream_return_home;
static bool app_exit_pending;
static volatile int connection_poor;
static unsigned adaptive_reconnects;
static unsigned video_reconnects;
static struct video_watchdog last_video_watchdog;
static struct video_progress_snapshot last_video_progress;
static uint32_t last_video_progress_at_ms;
static void cl_connection_quality(int status) {plat_atomic_store(&connection_poor,status==CONN_STATUS_POOR);}

static volatile int termination_error;
static char stage_text[96];
static uint32_t connection_stage_ms;

/* Moonlight's log lines go to the platform's debug output, not the screen. */
static void cl_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (!strncmp(line,"Received first video packet after ",34)) {
        perf_mark(PERF_FIRST_PACKET);
        plat_diagnostics_checkpoint("[FREEZE] first video packet received\n");
    }
    plat_log(line);
}

static void cl_stage_starting(int stage)
{
    connection_stage_ms=plat_now_ms();
    cl_log("[NET] %s start\n",LiGetStageName(stage));
    cl_log("Stage starting: %s\n", LiGetStageName(stage));
    snprintf(stage_text, sizeof(stage_text), "Starting %s...", LiGetStageName(stage));
    plat_diagnostics_checkpoint(stage_text);
#ifdef _XBOX
    switch(stage) {
    case STAGE_NAME_RESOLUTION:launch_set_status(LAUNCH_RESOLVING);break;
    case STAGE_RTSP_HANDSHAKE:launch_set_status(LAUNCH_NEGOTIATING);break;
    case STAGE_VIDEO_STREAM_INIT:case STAGE_VIDEO_STREAM_START:launch_set_status(LAUNCH_VIDEO);break;
    case STAGE_AUDIO_STREAM_INIT:case STAGE_AUDIO_STREAM_START:launch_set_status(LAUNCH_AUDIO);break;
    case STAGE_CONTROL_STREAM_INIT:case STAGE_CONTROL_STREAM_START:launch_set_status(LAUNCH_CONTROL);break;
    case STAGE_INPUT_STREAM_INIT:case STAGE_INPUT_STREAM_START:launch_set_status(LAUNCH_INPUT);break;
    default:launch_set_status(LAUNCH_CONNECTING);break;
    }
    if(stage>=STAGE_VIDEO_STREAM_INIT)art_pause(true);
#endif
    /* From here on the video renderer takes over the screen. */
    if (stage >= STAGE_VIDEO_STREAM_INIT) {
#ifdef _XBOX
        if(launch_active() && plat_atomic_load(&launch_handoff)!=2) {
            plat_atomic_store(&launch_handoff,1);
            while(plat_atomic_load(&launch_handoff)!=2)plat_sleep_ms(1);
        } else
#endif
        ui_suspended = true;
    }
}
static void cl_stage_complete(int stage)
{
#ifdef _XBOX
    if(stage==STAGE_INPUT_STREAM_START)launch_set_status(LAUNCH_WAITING);
#endif
    if(stage==STAGE_RTSP_HANDSHAKE)perf_record(PERF_RTSP,(uint64_t)(plat_now_ms()-connection_stage_ms)*1000);
    cl_log("[NET] %s done %u ms\n",LiGetStageName(stage),plat_now_ms()-connection_stage_ms);
    char freeze_stage[128];
    snprintf(freeze_stage,sizeof(freeze_stage),"[FREEZE] %s complete\n",LiGetStageName(stage));
    plat_diagnostics_checkpoint(freeze_stage);
}

static void cl_stage_failed(int stage, int err)
{
#ifdef _XBOX
    launch_set_status(LAUNCH_FAILED);
#endif
    cl_log("Stage failed: %s (error %d)\n", LiGetStageName(stage), err);
    snprintf(stage_text, sizeof(stage_text), "%s failed (error %d)", LiGetStageName(stage), err);
    plat_diagnostics_checkpoint(stage_text);
}

static void cl_connection_terminated(int err)
{
    cl_log("Connection terminated (error %d)\n", err);
    termination_error = err;
    connection_terminated = true;
}

struct launch_job {
    int app_id;
    STREAM_CONFIGURATION sc;
    bool ok;
};

static void *launch_task(void *arg)
{
    task_state(HOST_LAUNCHING);
    uint32_t begun=plat_now_ms();plat_log("[NET] launch start\n");
    struct launch_job *j = (struct launch_job *)arg;
    if(cfg.host_uuid[0] && !wake_identity(cfg.host_uuid,server.uuid)) {
        j->ok=false;server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");return NULL;
    }
    j->ok = gs_launch(&server, &j->sc, j->app_id, cfg.sops, cfg.local_audio);
    if(cfg.host_uuid[0] && !wake_identity(cfg.host_uuid,server.uuid)) {j->ok=false;server_ok=false;snprintf(server_error,sizeof(server_error),"%s","The PC at this IP has a different identity. Choose the intended PC again in Hosts.");}
    cl_log("[NET] launch done %u ms (ok=%d)\n",plat_now_ms()-begun,j->ok);
    return NULL;
}

struct connect_job {
    STREAM_CONFIGURATION *sc;
    CONNECTION_LISTENER_CALLBACKS *cl;
    DECODER_RENDERER_CALLBACKS *dr;
    AUDIO_RENDERER_CALLBACKS *ar;
    int ret;
};

static void *connect_task(void *arg)
{
    task_state(HOST_NEGOTIATING);
    if(plat_atomic_load(&task_cancel))return NULL;
    uint32_t begun=plat_now_ms();plat_log("[NET] LiStartConnection start\n");
    struct connect_job *j = (struct connect_job *)arg;
    j->ret = LiStartConnection(&server.info, j->sc, j->cl, j->dr, j->ar, NULL, 0, NULL, 0);
    perf_record(PERF_NEGOTIATION,(uint64_t)(plat_now_ms()-begun)*1000);
    if(j->ret==0)perf_mark(PERF_CONNECTED);
#ifdef _XBOX
    launch_set_status(j->ret==0?LAUNCH_WAITING:LAUNCH_FAILED);
#endif
    cl_log("[NET] LiStartConnection TOTAL %u ms (result=%d)\n",plat_now_ms()-begun,j->ret);
    return NULL;
}

static void draw_connecting(void *ctx, uint32_t t)
{
#ifdef _XBOX
    if(launch_active()){draw_launch(ctx,t);return;}
#endif
    ui_draw_busy((const char *)ctx, stage_text, t);
}

static bool show_stream_stats(uint32_t elapsed)
{
    struct video_stats vs;
    struct ui_stat st[12];
    struct performance_sample measured;video_get_session_performance(&measured);
    char title[64];
    int n = 0, b;
    bool retry = connection_terminated && termination_error != ML_ERROR_GRACEFUL_TERMINATION;

    video_get_stats(&vs);
    if (connection_terminated && termination_error != ML_ERROR_GRACEFUL_TERMINATION)
        snprintf(title, sizeof(title), ui_translate("Connection lost (error %d)"), termination_error);
    else
        snprintf(title, sizeof(title), "%s",ui_translate("Stream ended"));

    st[n].label = "Frames received / decoded / shown";
    snprintf(st[n++].value, 64, "%u / %u / %u", vs.received, vs.decoded, vs.rendered);
    st[n].label = "Dropped (decoder too slow)";
    snprintf(st[n++].value, 64, "%u", vs.dropped);
    st[n].label = "Decode time per frame";
    snprintf(st[n++].value, 64, ui_translate("%.1f ms (%d threads)"), vs.avg_decode_us / 1000.0, vs.decode_threads);
    st[n].label = "Render time per frame";
    snprintf(st[n++].value, 64, "%.1f ms (%s%s)", vs.avg_render_us / 1000.0, video_renderer_name(vs.renderer),
             vs.renderer == RENDERER_GPU && cfg.vsync ? ", incl. v-sync" : "");
    st[n].label="Requested / negotiated FPS";snprintf(st[n++].value,64,"%d / not exposed by host",cfg.fps);
    st[n].label="Received callback FPS";snprintf(st[n++].value,64,"%.2f",measured.callback_fps);
    st[n].label="Decoded FPS";snprintf(st[n++].value,64,"%.2f",measured.decoded_fps);
    st[n].label="Presented FPS (backend)";snprintf(st[n++].value,64,"%.2f",measured.presented_fps);

    ui_draw_stream_stats(title, st, n, retry ? "Press A to reconnect or B to return. The app stays open on the PC." :
                        "The app keeps running on the PC. Use \"Quit running app\" to close it.", retry);
    ui_present();
    do { b = wait_button(); } while (!(b & (A_FLAG | B_FLAG)));
    return retry && (b & A_FLAG) && !(b & B_FLAG);
}

static void save_session_report(uint32_t elapsed)
{
    char text[2048];
    struct video_stats vs;
    struct stream_options effective;
    int n;
    if (!cfg.session_report) return;
    config_profile_capture(&effective,&cfg);
    video_get_stats(&vs);
    n = snprintf(text, sizeof(text),
        "Moonlight session report\nvideo=%dx%d@%d\nbitrate_kbps=%d\nfast_decode=%d\nfast_decode_saved=%d\nimage_quality=%d\n"
        "duration_ms=%u\nreceived=%u\ndecoded=%u\nrendered=%u\ndropped=%u\ndecode_errors=%u\n"
        "shown_fps=%.2f\ndecode_ms_smoothed=%.2f\nrender_ms_smoothed=%.2f\ndecode_threads=%d\n"
        "connection_terminated=%d\ntermination_error=%d\n",
        cfg.width, cfg.height, cfg.fps, cfg.bitrate_kbps, effective.fast_decode,cfg.fast_decode,effective.image_quality,elapsed,
        vs.received, vs.decoded, vs.rendered, vs.dropped, vs.decode_errors,
        elapsed ? vs.rendered * 1000.0 / elapsed : 0.0, vs.avg_decode_us / 1000.0,
        vs.avg_render_us / 1000.0, vs.decode_threads, connection_terminated,
        connection_terminated ? termination_error : 0);
    if(n>0 && (size_t)n<sizeof(text)) {
        struct performance_sample sample;video_get_session_performance(&sample);
        char tail[96],payload[40];
        if(sample.tail_valid)snprintf(tail,sizeof(tail),"decode_p95_us=%u\ndecode_p99_us=%u",sample.decode_p95_us,sample.decode_p99_us);
        else snprintf(tail,sizeof(tail),"decode_p95_us=unavailable\ndecode_p99_us=unavailable");
        if(cfg.stats_overlay)snprintf(payload,sizeof(payload),"%.3f",sample.payload_mbps);
        else snprintf(payload,sizeof(payload),"unavailable");
        n+=snprintf(text+n,sizeof(text)-(size_t)n,
            "stream_profile=%s\ndecode_avg_us=%u\n%s\nqueue_age_us=%u\nqueue_peak_us=%u\n"
            "requested_fps=%d\nnegotiated_fps=unknown\nnegotiated_fps_source=not_exposed_by_host\n"
            "callback_fps=%.3f\ndecoded_fps=%.3f\npresent_fps=%.3f\nincoming_h264_payload_mbps=%s\n"
            "packet_loss=unavailable\nfec_recovered=unavailable\nfec_unrecoverable=unavailable\n"
            "percentiles=rolling_256_samples; Detailed/Developer overlay required\n",
            config_profile_key(config_video_preset(&cfg)),sample.decode_avg_us,tail,sample.queue_us,sample.queue_peak_us,
            cfg.fps,sample.callback_fps,sample.decoded_fps,sample.presented_fps,payload);
    }
    if (n < 0 || (size_t)n >= sizeof(text) || !storage_write("last-session.txt", text, (size_t)n))
        message(ICON_INFO, "Report not saved", "Couldn't write last-session.txt. Streaming is unaffected.");
}
static void save_video_stall_report(int video_error,const char *termination_reason)
{
#ifdef _XBOX
    if(!last_video_watchdog.classifications)return;
    struct performance_sample sample;video_get_session_performance(&sample);
    struct video_stats video_stats_snapshot;video_get_stats(&video_stats_snapshot);
    char text[1600];
    int n=snprintf(text,sizeof(text),
        "MoonX360 video stall summary\nlast_classification=%s\nclassifications_mask=%u\n"
        "max_stall_ms=%u\nrecovery_attempts_L1_to_L6=%u,%u,%u,%u,%u,%u\n"
        "successful_recoveries=%u\nfailed_recoveries=%u\nmax_queue_age_ms=%u\n"
        "max_fence_age_ms=%u\nRX=%u\nassembled=%u\nsubmitted=%u\ncallback_entered=%u\ncallback_returned=%u\ndecoded=%u\n"
        "queued=%u\nselected=%u\nuploaded=%u\nGPU_submissions=%u\n"
        "Present_calls=%u\nPresent_CPU_completions=%u\nlast_frame_serial=%u\n"
        "decoder_errors=%u\nRTP_FEC_recovered=%u\nRTP_FEC_failed=%u\n"
        "termination=%s\nvideo_error=%d\n"
        "Present_CPU_completion_does_not_prove_scanout=1\n",
        video_stall_name(last_video_watchdog.last_kind),last_video_watchdog.classifications,
        last_video_watchdog.maximum_stall_ms,
        last_video_watchdog.attempts[1],last_video_watchdog.attempts[2],
        last_video_watchdog.attempts[3],last_video_watchdog.attempts[4],
        last_video_watchdog.attempts[5],last_video_watchdog.attempts[6],
        last_video_watchdog.successes,last_video_watchdog.failures,
        last_video_progress.max_queue_age_ms,last_video_progress.max_gpu_wait_ms,
        last_video_progress.count[VP_RX],last_video_progress.count[VP_ASSEMBLED],
        last_video_progress.count[VP_SUBMITTED],last_video_progress.count[VP_CALLBACK_ENTERED],
        last_video_progress.count[VP_CALLBACK_RETURNED],last_video_progress.count[VP_DECODED],
        last_video_progress.count[VP_QUEUED],last_video_progress.count[VP_SELECTED],
        last_video_progress.count[VP_UPLOADED],last_video_progress.count[VP_GPU_SUBMITTED],
        last_video_progress.count[VP_PRESENT_CALLED],last_video_progress.count[VP_PRESENT_COMPLETED],
        last_video_progress.frame_serial,video_stats_snapshot.decode_errors,sample.fec_recovered,sample.fec_failed,
        termination_reason,video_error);
    static const char *stage_names[VP_STAGE_COUNT]={"RX","assembled","submitted","callback_entered","callback_returned","decoded",
        "queued","selected","upload_started","uploaded","GPU_submitted","Present_called","Present_completed",
        "render_iteration","audio","input","fence_completed","IDR_requested","decoder_reset"};
    if(n>0 && (size_t)n<sizeof(text))for(int i=0;i<VP_STAGE_COUNT;i++) {
        uint32_t age=last_video_progress.count[i]?
            last_video_progress_at_ms-last_video_progress.last_ms[i]:UINT32_MAX;
        int wrote=snprintf(text+n,sizeof(text)-(size_t)n,"last_%s_age_ms=%u\n",stage_names[i],age);
        if(wrote<0 || (size_t)wrote>=sizeof(text)-(size_t)n){n=-1;break;}
        n+=wrote;
    }
    if(n>0 && (size_t)n<sizeof(text) && !storage_write("last-video-stall.txt",text,(size_t)n))
        plat_log("[VIDEO STALL] last-video-stall.txt could not be saved\n");
#else
    (void)video_error;(void)termination_reason;
#endif
}

#ifdef _XBOX
static double last_capture_rates[4];
static void save_latency_capture(const struct video_stats *first,const struct video_stats *last,
                                 uint32_t first_complete)
{
    if(!cfg.diagnostic_log)return;
    struct performance_sample s;video_get_session_performance(&s);
    uint64_t duration=perf_capture_duration_us();
    uint32_t ms=(uint32_t)(duration/1000);
    /* The stopped snapshot already subtracts the capture baseline and uses
     * that counter's own window. Do not subtract first_complete twice. */
    (void)first_complete;
    last_capture_rates[0]=s.complete_frame_fps;
    last_capture_rates[1]=ms?(last->received-first->received)*1000.0/ms:0.0;
    last_capture_rates[2]=ms?(last->decoded-first->decoded)*1000.0/ms:0.0;
    last_capture_rates[3]=ms?(last->rendered-first->rendered)*1000.0/ms:0.0;
    char report[6144];size_t used=0;
#define CAP(...) do {if(used<sizeof(report)){int wrote=snprintf(report+used,sizeof(report)-used,__VA_ARGS__);if(wrote<0)return;used+=(size_t)wrote;}} while(0)
    CAP("MoonX360 latency capture\nwindow_ms=%u\nprofile=%s\nresolution=%dx%d\nrequested_fps=%d\nnegotiated_fps=unknown (host does not expose it)\nbitrate_kbps=%d\npacket_size=%d\nrequested_slices=%d (0=Auto)\nhost_type=%s\nvsync=%d\n",
        ms,"Stream",cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps,cfg.packet_size,
        cfg.slice_count,gs_host_type_name(server.metadata.type),cfg.vsync);
    CAP("fps_complete_rtp=%.3f\nfps_decoder_callback=%.3f\nfps_decoded=%.3f\nfps_present_calls=%.3f\n",
        last_capture_rates[0],last_capture_rates[1],last_capture_rates[2],last_capture_rates[3]);
    CAP("udp_packets=%u\nudp_bytes=%u\nrtp_oos=%u\nrtp_late=%u\nrtp_invalid=%u\nfec_recovered_packets=%u\nfec_failed_data_deficit=%u\nframe_loss_notifications=%u\npacket_loss_exact=unavailable\n",
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_PACKETS),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_BYTES),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_OOS),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_LATE),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_INVALID),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_RECOVERED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_FAILED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FRAMES_LOST));
    CAP("rtp_data_packets_accepted=%u\nrtp_fec_packets_accepted=%u\nrtp_video_data_packets_expected_session=%u\nrtp_fec_packets_expected_session=%u\n",
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_DATA_ACCEPTED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_FEC_ACCEPTED),
        s.expected_video_data_packets,s.expected_fec_packets);
    CAP("udp_packets_per_sec=%.3f\nudp_bytes_per_sec=%.3f\n",
        ms?perf_last_counter_read(PERF_C_VIDEO_PACKETS)*1000.0/ms:0.0,
        ms?perf_last_counter_read(PERF_C_VIDEO_BYTES)*1000.0/ms:0.0);
    if(s.rtt_valid)CAP("rtt_last_ms=%u\n",s.rtt_ms);else CAP("rtt_last_ms=unavailable\n");
    static const struct {int metric;const char *name;} fields[]={
        {PERF_INPUT_INTERVAL,"input_poll_interval_us"},{PERF_INPUT_WORK,"input_poll_work_us"},
        {PERF_CONTROLLER_SAMPLE_ENQUEUE,"controller_sample_enqueue_us"},
        {PERF_CONTROLLER_QUEUE_SEND,"controller_queue_send_us"},
        {PERF_CONTROLLER_LOCAL,"controller_local_latency_us"},
        {PERF_INPUT_QUEUE_DEPTH,"input_queue_depth_sampled"},
        {PERF_INPUT_QUEUE_AGE,"input_holder_age_at_dequeue_us"},
        {PERF_INPUT_OLDEST_AGE,"input_oldest_holder_age_sampled_us"},
        {PERF_INPUT_SEND_WORK,"input_send_work_us"},
        {PERF_VIDEO_RECV_SAMPLED,"udp_recv_syscall_sampled_us"},
        {PERF_VIDEO_DECRYPT_SAMPLED,"decrypt_sampled_us"},
        {PERF_VIDEO_RTP_SAMPLED,"rtp_cpu_sampled_us"},
        {PERF_VIDEO_RTP_WAIT,"rtp_observed_gap_wait_us"},
        {PERF_VIDEO_RTP_FRAME_SPAN,"rtp_fec_block_span_us"},
        {PERF_VIDEO_DEPACKETIZE,"depacketize_sampled_us"},
        {PERF_VIDEO_DU_DEPTH,"decode_queue_depth"},
        {PERF_VIDEO_DU_AGE,"decode_queue_age_us"},
        {PERF_H264_DECODE,"h264_decode_us"},{PERF_POST_DECODE,"post_decode_handling_us"},
        {PERF_HOST_PROCESSING,"host_reported_processing_us"},
        {PERF_Y_TRANSFER,"y_transfer_us"},{PERF_U_TRANSFER,"u_transfer_us"},
        {PERF_V_TRANSFER,"v_transfer_us"},{PERF_YUV_TRANSFER,"yuv_transfer_us"},
        {PERF_CACHED_FREE_SLOTS,"cached_free_texture_slots"},
        {PERF_LEGACY_TEXTURE_UPLOAD,"legacy_texture_upload_us"},
        {PERF_FRAME_READY_PRESENT,"frame_ready_present_us"},
        {PERF_PRESENT_INTERVAL,"present_interval_us"},{PERF_PRESENT_CALL,"present_call_cpu_us"},
        {PERF_CPU_SUBMIT,"cpu_gpu_submit_us"},
        {PERF_AUDIO_DECODE,"opus_decode_us"},{PERF_AUDIO_BUFFERS,"audio_buffers"},
        {PERF_AUDIO_QUEUED_MS,"audio_queued_ms"}
    };
    for(unsigned i=0;i<sizeof(fields)/sizeof(fields[0]);i++){
        struct perf_summary p;perf_get_summary(fields[i].metric,&p);
        CAP("%s n=%u current=%u ema=%u p50=%u p95=%u p99=%u max=%u\n",
            fields[i].name,p.count,p.current,p.ema,p.p50,p.p95,p.p99,p.max);
    }
    {struct perf_summary q;perf_get_summary(PERF_VIDEO_DU_AGE,&q);
     CAP("decode_queue_p95_frame_budgets=%.3f\ndecode_queue_p99_frame_budgets=%.3f\n",
         cfg.fps?q.p95*cfg.fps/1000000.0:0.0,cfg.fps?q.p99*cfg.fps/1000000.0:0.0);}
    struct perf_summary audio_drops,audio_glitches;
    perf_get_summary(PERF_AUDIO_QUEUE_FULL,&audio_drops);
    perf_get_summary(PERF_AUDIO_GLITCHES,&audio_glitches);
    CAP("input_coalesced=%u\ninput_queue_full=%u\nrtp_gap_filled_frames=%u\nrtp_gap_unresolved_frames=%u\naudio_overflow_drops=%u\naudio_engine_glitches=%u\n",
        (unsigned)perf_last_counter_read(PERF_C_INPUT_COALESCED),
        (unsigned)perf_last_counter_read(PERF_C_INPUT_QUEUE_FULL),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_WAIT_RECOVERED),
        (unsigned)perf_last_counter_read(PERF_C_VIDEO_WAIT_LOST),
        (unsigned)audio_drops.total,(unsigned)audio_glitches.total);
    CAP("gpu_execution_timestamp=unavailable\nfence_completion_age=unavailable\ncontroller_to_photon=unavailable\n");
    CAP("cached_texture_slot_starvation=%u\npresent_duplicate_local_sequence=%u\n",
        s.starvation,s.present_duplicate_local_sequence);
#undef CAP
    if(used<sizeof(report))storage_write("latency-capture.txt",report,used);
}
#endif

static void record_session(int app_id,const char *title,uint32_t elapsed)
{
    if(!cfg.history_enabled)return;
    struct performance_sample sample;video_get_session_performance(&sample);
    struct video_stats vs;video_get_stats(&vs);
    if(!vs.rendered)return; /* A failed first-frame launch is not a recent game. */
    if(!sample.budget_us)sample.budget_us=1000000/(cfg.fps>0?cfg.fps:60);
    sample.target_fps=cfg.fps;
    if(!sample.shown_fps && elapsed)sample.shown_fps=vs.rendered*1000.0/elapsed;
    struct performance_result result=performance_assess(&sample);
    struct session_record record;memset(&record,0,sizeof(record));
    for(int i=0;i<app_count;i++)if(apps[i].id==app_id){snprintf(record.app_uuid,sizeof(record.app_uuid),"%s",apps[i].uuid);break;}
    time_t clock=time(NULL);record.timestamp=clock>0?(unsigned)clock:0;
    history_text(record.host,sizeof(record.host),host_key());history_text(record.app,sizeof(record.app),title);
    record.app_id=app_id;record.width=cfg.width;record.height=cfg.height;record.fps=cfg.fps;record.bitrate=cfg.bitrate_kbps;
    record.shown_milli=(unsigned)(sample.shown_fps*1000.0);record.decode_avg_us=sample.decode_avg_us;
    record.decode_p99_us=sample.decode_p99_us;record.tail_valid=sample.tail_valid;
    record.rtt_ms=sample.rtt_ms;record.rtt_valid=sample.rtt_valid;record.grade=result.grade;record.cause=result.cause;
    history_push(&session_history,&record);
    char text[SESSION_HISTORY_BYTES];size_t length=history_encode(&session_history,text,sizeof(text));
    history_save_failed=!length || !storage_write("sessions.tsv",text,length);
    if(history_save_failed)plat_log("Session history retained in RAM; save failed.\n");
}
static const struct session_record *latest_session(void)
{
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,host_key()))return session_history.records+i;
    return NULL;
}
static void record_date(const struct session_record *r,char *out,size_t size)
{
    time_t t=(time_t)r->timestamp;struct tm *utc=r->timestamp?gmtime(&t):NULL;
    if(!utc || !strftime(out,size,"%Y-%m-%d %H:%M UTC",utc))snprintf(out,size,"Clock unavailable");
}
static void session_details(const struct session_record *r)
{
    struct ui_stat rows[7];int n=0;char note[256],date[48];record_date(r,date,sizeof(date));
    rows[n].label="Host";snprintf(rows[n++].value,64,"%s",host_label(r->host));
    rows[n].label="Stream";snprintf(rows[n++].value,64,"%dx%d @ %d | %d Mbps",r->width,r->height,r->fps,r->bitrate/1000);
    rows[n].label="Shown FPS";snprintf(rows[n++].value,64,"%.2f",r->shown_milli/1000.0);
    rows[n].label="Decode average / p99";
    if(r->tail_valid)snprintf(rows[n++].value,64,ui_translate("%.2f / %.2f ms (tail window)"),r->decode_avg_us/1000.0,r->decode_p99_us/1000.0);
    else snprintf(rows[n++].value,64,"%.2f ms / N/A",r->decode_avg_us/1000.0);
    rows[n].label="RTT";if(r->rtt_valid)snprintf(rows[n++].value,64,"%u ms",r->rtt_ms);else snprintf(rows[n++].value,64,"N/A");
    rows[n].label="Connection";snprintf(rows[n++].value,64,"%s",performance_grade(r->grade));
    rows[n].label="Likely bottleneck";snprintf(rows[n++].value,64,"%s",performance_cause_name(r->cause));
    snprintf(note,sizeof(note),ui_translate("%s. Tail percentiles require telemetry. Low shown FPS alone does not prove network loss.%s"),date,
        history_save_failed?ui_translate(" History not saved to disk."):"");
    ui_draw_stats(r->app,rows,n,note);ui_present();wait_button();
}
static void history_menu(void)
{
    int location=ui_location_enter("Recent Sessions");
    int sel=0;
    if(!session_history.count) {message(ICON_INFO,"Recent Sessions","Play a session to create a summary. History is saved only after streaming stops.");{ui_location_restore(location);return;}}
    for(;;) {
        struct ui_setting rows[SESSION_HISTORY_MAX];char values[SESSION_HISTORY_MAX][128],help[SESSION_HISTORY_MAX][192];
        for(int i=0;i<session_history.count;i++) {
            const struct session_record *r=session_history.records+i;char date[48];record_date(r,date,sizeof(date));
            snprintf(values[i],sizeof(values[i]),"%dp%d | %d Mbps | %.0f FPS | %s",r->height,r->fps,r->bitrate/1000,r->shown_milli/1000.0,performance_grade(r->grade));
            snprintf(help[i],sizeof(help[i]),"%s | %s | %s",date,host_label(r->host),performance_cause_name(r->cause));
            rows[i].label=r->app;rows[i].value=values[i];rows[i].help=help[i];
        }
        ui_draw_list("Recent Sessions",rows,session_history.count,sel);ui_present();int key=wait_button();
        if(key&B_FLAG){ui_location_restore(location);return;}
        if(tab_key(key,UI_SETTINGS)){ui_location_restore(location);return;}
        if(key&UP_FLAG)sel=(sel+session_history.count-1)%session_history.count;
        if(key&DOWN_FLAG)sel=(sel+1)%session_history.count;
        if(key&A_FLAG)session_details(session_history.records+sel);
    }
}
static void advisor_menu(void)
{
    const struct session_record *r=latest_session();
    if(!r) {message(ICON_INFO,"Performance Advisor","No session summary for this host. Enable Session history in System and play a session.");return;}
    for(;;) {
        bool apply=r->grade==PERF_UNSTABLE && config_video_preset(&cfg)!=CONFIG_PROFILE_STANDARD;
        char mode[64],latency[40];snprintf(mode,sizeof(mode),"%dp%d | %d Mbps",r->height,r->fps,r->bitrate/1000);
        if(r->rtt_valid)snprintf(latency,sizeof(latency),"%u ms",r->rtt_ms);else snprintf(latency,sizeof(latency),"Not measured");
        ui_draw_performance(performance_grade(r->grade),mode,r->shown_milli/1000.0f,
            r->cause==PERF_CPU?"CPU limited":r->tail_valid?"See analysis":"Tail not measured",latency,
            performance_cause_name(r->cause),apply?"Recommended: Standard / 720p30 / 12 Mbps. Apply changes only the next connection.":
            "Analysis uses your last session. No new benchmark or automatic settings change.",apply);
        ui_present();int key=wait_button();if(key&B_FLAG)return;if(key&X_FLAG)session_details(r);
        if(tab_key(key,UI_SETTINGS))return;
        if((key&A_FLAG)&&apply) {config_apply_preset(&cfg,CONFIG_PROFILE_STANDARD);
            bool saved=config_save(&cfg);message(ICON_CHECK,"Safe profile selected",saved?"Standard / 720p30 / 12 Mbps. Applies on next connection.":"Applies next connection; settings could not be saved.");return;}
    }
}

static bool stream_once(int app_id, const char *app_title)
{
    struct video_watchdog watchdog;memset(&watchdog,0,sizeof(watchdog));
    struct video_progress_snapshot progress;memset(&progress,0,sizeof(progress));
    uint32_t last_watchdog_ms=0;
    bool watchdog_reconnect=false;
    uint32_t connection_begun=plat_now_ms();
    stream_return_home=false;
#ifdef _XBOX
    int cover_delay=cfg.launch_cover_ms;
    struct launch_settings prefs;launch_settings_load(&prefs);
    int pref=launch_setting_find(&prefs,host_key(),app_id);
    if(pref>=0){if(prefs.items[pref].seconds>=0)cover_delay=prefs.items[pref].seconds*1000;if(prefs.items[pref].desktop)cover_delay=0;}
    if(aurora_direct_active)cover_delay=0;
    /* Explicit per-host/app Desktop flag is authoritative. English protocol
     * title is a convenience fallback for previously configured hosts. */
    if(pref<0 && !strcmp(app_title,"Desktop"))cover_delay=0;
    launch_begin(cover_delay,cfg.launch_animation);launch_connecting=false;plat_atomic_store(&launch_handoff,0);
    memset(&launch_app,0,sizeof(launch_app));launch_app.name=app_title;
    for(int i=0;i<app_count;i++)if(apps[i].id==app_id){launch_app.art=app_art[i];launch_app.generation=art_generation[i];break;}
    if(!aurora_direct_active && !launch_app.art)launch_app.art=home_art_get(&home_art,home_key(),app_id,&launch_app.generation);
    unsigned char pin_random[4];crypto_random(pin_random,sizeof(pin_random));
    for(int pin=0;pin<4;pin++)launch_pair_pin[pin]=(char)('0'+pin_random[pin]%10);launch_pair_pin[4]=0;
    launch_ui_started=plat_now_ms();ui_launch_begin(&launch_app,launch_ui_started,cfg.launch_animation);
    ui_launch_pair_pin(launch_pair_pin);
    ui_launch_session("Stream",cfg.width,cfg.height,cfg.fps,cfg.bitrate_kbps);
    ui_launch_crt_note(config_crt_profile(&cfg) && plat_crt_output_status()!=1);
    /* Capture origin and hide the original tile before freezing borrowed commands.
     * Then prioritize its artwork before the expensive GPU preparation. */
    ui_draw_software();
    if(!aurora_direct_active) {
        art_launch_begin(app_id);art_launch_tick();
        /* Draining the mailbox may have replaced or evicted the borrowed image. */
        launch_app.art=NULL;launch_app.generation=0;
        for(int i=0;i<app_count;i++)if(apps[i].id==app_id){launch_app.art=app_art[i];launch_app.generation=art_generation[i];break;}
        if(!launch_app.art)launch_app.art=home_art_get(&home_art,home_key(),app_id,&launch_app.generation);
    }
    int aw,ah;ui_art_size(&aw,&ah);launch_offer_art(launch_app.art,aw,ah,launch_app.generation);
    launch_prepare();draw_launch(NULL,launch_ui_started);launch_present();
#endif
    discovery_pause();
#ifdef _XBOX
    if(launch_cancelled()){launch_end();return false;}
#endif
    refresh_server();
    if(task_was_cancelled || !server_ok || !server.paired) {
#ifdef _XBOX
        if(!aurora_direct_active && !task_was_cancelled && server_ok && !server.paired) {
            do_pair();if(!task_was_cancelled && server.paired)refresh_server();
        }
        if((task_was_cancelled || !server_ok || !server.paired) && launch_active())launch_end();
#else
        if(!aurora_direct_active && !task_was_cancelled && server_ok && !server.paired){do_pair();if(!task_was_cancelled && server.paired)refresh_server();}
#endif
        if(task_was_cancelled)return false;
        if(!server_ok){if(!aurora_direct_active)recover_host_ui();return false;}
        if(!server.paired)return false;
    }
    cl_log("[FREEZE] prelaunch generation=%u selected_app=%d running_app=%d cancel=%d\n",
           session_generation,app_id,server.current_game,plat_atomic_load(&task_cancel));
    if(server.current_game && server.current_game!=app_id) {
#ifdef _XBOX
        launch_end();
#endif
        message(ICON_INFO,"Another app is running","Open the running app with X, then choose Stop app.");return false;
    }

    /* A cached online flag can become stale between opening the library and
     * pressing Play. Validate/recover before every launch, never by IP alone. */
#ifndef _XBOX
    stop_art_loader(&art_worker); /* libxenon image decoder uses the graphics device. */
#endif
    perf_flush_menu(); /* The one cover worker can finish its pinned launch image. */
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    perf_mark(PERF_CONNECT_BEGIN);
    perf_request_fps(PERF_FPS_PROFILE,cfg.fps,0);
    struct launch_job lj;
    struct connect_job cj;
    CONNECTION_LISTENER_CALLBACKS cl;
    DECODER_RENDERER_CALLBACKS dr;
    AUDIO_RENDERER_CALLBACKS ar;
    struct video_options vo;
#ifdef _XBOX
    memset(last_capture_rates,0,sizeof(last_capture_rates));
    struct video_stats capture_first,capture_last;
    uint32_t capture_first_complete=0;
    bool capture_closed=false;
#endif
    char title[128], msg[200];
    uint32_t started, elapsed, last_network_ms;
    bool local_exit;
#ifdef _XBOX
    bool launch_timed_out=false,launch_watch_video=false;
    uint32_t launch_watch_started=0,first_media_since=0;
#endif
    int adapt_reason=0;
    struct adaptive_stream adaptation={0};
    struct perf_pressure pressure_previous={0};perf_pressure_read(&pressure_previous);
    plat_atomic_store(&connection_poor,0);
    int video_error=VIDEO_STREAM_OK;

    stream_return_home = false;
    ui_home_cancel_prepare();
    ui_drop_main_cache();

    memset(&lj, 0, sizeof(lj));
    LiInitializeStreamConfiguration(&lj.sc);
    lj.app_id = app_id;
    lj.sc.width = cfg.width;
    lj.sc.height = cfg.height;
    lj.sc.fps = cfg.fps;
    lj.sc.bitrate = cfg.bitrate_kbps;
    lj.sc.packetSize = cfg.packet_size;
    lj.sc.streamingRemotely = STREAM_CFG_AUTO;
    lj.sc.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
#ifdef _XBOX
    lj.sc.audioConfiguration=audio_select_configuration(cfg.audio_mode==1);
    if(audio_fallback_reason())plat_log(audio_fallback_reason());
#endif
    lj.sc.supportedVideoFormats = VIDEO_FORMAT_H264;
    lj.sc.clientRefreshRateX100 = plat_display_refresh_x100();
    lj.sc.colorSpace = video_colorspace(cfg.width, cfg.height);
    lj.sc.colorRange = COLOR_RANGE_LIMITED;
    /* Video decryption would cost CPU time we don't have; audio is cheap. */
    lj.sc.encryptionFlags = ENCFLG_AUDIO;
    perf_request_fps(PERF_FPS_STREAM_CONFIG,lj.sc.fps,lj.sc.clientRefreshRateX100);

    snprintf(title, sizeof(title), ui_translate("Starting %s"), app_title);
    plat_diagnostics_checkpoint(title);
    snprintf(msg, sizeof(msg), ui_translate("%dx%d at %d FPS, %d Mbps"), cfg.width, cfg.height, cfg.fps, cfg.bitrate_kbps / 1000);
#ifdef _XBOX
    launch_set_status(LAUNCH_PREPARING);
    run_task(launch_task,&lj,draw_launch,NULL);
    cl_log("[FREEZE] host request generation=%u app=%d result=%d resumed=%d\n",
           session_generation,app_id,lj.ok,server.launch_resumed);
    if(lj.ok && server.launch_resumed)launch_set_wait(0);
    if(launch_cancelled()){launch_end();return false;}
#else
    run_busy(title, msg, launch_task, &lj);
    if(task_was_cancelled)return false;
#endif
    perf_mark(PERF_LAUNCH_RESPONSE);
    if (!lj.ok) {
#ifdef _XBOX
        launch_end();
#endif
        perf_flush();
        perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
        plat_log(gs_error());
        plat_diagnostics_flush();
        message(ICON_ERROR, gs_error_kind()==GS_ERROR_PERMISSION?"Permission required":gs_error_kind()==GS_ERROR_APP_MISSING?"Game no longer available":"Couldn't start the app",!server_ok && server_error[0]?server_error:gs_error());
        return false;
    }

    LiInitializeConnectionCallbacks(&cl);
    cl.stageStarting = cl_stage_starting;
    cl.stageComplete = cl_stage_complete;
    cl.stageFailed = cl_stage_failed;
    cl.connectionTerminated = cl_connection_terminated;
    cl.connectionStatusUpdate=cl_connection_quality;
    cl.logMessage = cl_log;
    cl.rumble = input_rumble;
    memset(&vo, 0, sizeof(vo));
    struct stream_options effective;
    config_profile_capture(&effective,&cfg);
    vo.fast_decode = effective.fast_decode!=0;
    vo.renderer = cfg.renderer;
    vo.vsync = cfg.vsync;vo.tear_limit = cfg.tear_limit;
    vo.stats_overlay = cfg.stats_overlay && plat_has_diagnostics();
    vo.overlay_mode=config_overlay_mode(&cfg);
    vo.shader_mode=effective.image_quality;
    vo.decode_workers=cfg.decode_workers;vo.thread_layout=cfg.thread_layout;
    vo.connection_started_ms=connection_begun;
    vo.target_fps = cfg.fps;
    vo.bitrate_kbps = cfg.bitrate_kbps;
    vo.width = cfg.width;
    vo.height = cfg.height;
    vo.slice_count = cfg.slice_count;
    vo.refresh_interval_ms = cfg.refresh_interval_ms;
    vo.refresh_smoothing=effective.refresh_smoothing;vo.smoothing_strength=effective.smoothing_strength;
    vo.crt_clarity = effective.crt_clarity!=0;vo.packet_size=cfg.packet_size;
    snprintf(vo.host_name,sizeof(vo.host_name),"%s",host_display_name());
    vo.color_space = lj.sc.colorSpace;
    perf_request_fps(PERF_FPS_VIDEO_OPTIONS,vo.target_fps,0);
    video_set_options(&vo);
    video_init_callbacks(&dr);
    audio_init_callbacks(&ar);

    connection_terminated = false;
    termination_error = 0;
    ui_suspended = false;
    snprintf(stage_text, sizeof(stage_text), "Connecting...");
    cj.sc = &lj.sc;
    cj.cl = &cl;
    cj.dr = &dr;
    cj.ar = &ar;
    cj.ret = -1;
    snprintf(title, sizeof(title), ui_translate("Connecting to %s"), host_display_name());
#ifdef _XBOX
    launch_connecting=true;
    launch_set_status(LAUNCH_CONNECTING);
#endif
    task_interrupt_transport=true;task_limit_ms=HOST_NEGOTIATION_MS;
    run_task(connect_task, &cj, draw_connecting, title);
    task_interrupt_transport=false;
    if(task_was_cancelled || task_timed_out) {
        if(cj.ret==0)LiStopConnection();
#ifdef _XBOX
        launch_end();
#endif
        ui_suspended=false;
        if(task_timed_out)message(ICON_ERROR,"Connection timed out","Stream negotiation exceeded the time limit. Check the PC and try again.");
        return false;
    }
#ifdef _XBOX
    if(cj.ret!=0 && !launch_cancelled() && lj.sc.audioConfiguration==AUDIO_CONFIGURATION_51_SURROUND) {
        /* LiStartConnection unwinds failed initialization before returning. Retry once
         * with stereo, keeping the user's saved surround preference for future sessions. */
        ui_suspended=false;plat_atomic_store(&launch_handoff,0);
        /* Keep the owned atlas/art and visual clock through the stereo retry. */
        launch_retry();
        launch_present();
        lj.sc.audioConfiguration=audio_select_configuration(false);
        connection_terminated=false;termination_error=0;
        snprintf(stage_text,sizeof(stage_text),"Connecting...");
        task_interrupt_transport=true;task_limit_ms=HOST_NEGOTIATION_MS;
        run_task(connect_task,&cj,draw_connecting,title);task_interrupt_transport=false;
    }
#endif

    if(task_was_cancelled || task_timed_out) {
        if(cj.ret==0)LiStopConnection();
#ifdef _XBOX
        launch_end();
#endif
        ui_suspended=false;
        if(task_timed_out)message(ICON_ERROR,"Connection timed out","Stream negotiation exceeded the time limit. Check the PC and try again.");
        return false;
    }
    if (cj.ret != 0) {
#ifdef _XBOX
        bool cancelled=launch_cancelled();launch_end();if(cancelled){ui_suspended=false;return false;}
#endif
        perf_flush();
        perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
        plat_connection_trace_flush();
        ui_suspended = false;
        plat_diagnostics_flush();
        snprintf(msg, sizeof(msg), ui_translate("%s\n\nCheck that UDP ports 47998-48010 aren't blocked by the PC's firewall."),
                 stage_text);
        message(ICON_ERROR, "Couldn't connect", msg);
        return false;
    }

    plat_diagnostics_checkpoint("Releasing menu GPU textures for streaming\n");
#ifndef _XBOX
    plat_release_menu_textures();
#endif
    input_configure(cfg.quit_combo, cfg.stick_deadzone);
    input_calibrate(cfg.left_min,cfg.left_max,cfg.right_min,cfg.right_max);
#ifdef _XBOX
    input_configure_low_latency(config_overlay_mode(&cfg)==3 && cfg.stream_profile==0 && !cfg.user_profile[0]);
    ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
    input_configure_pointer(cfg.mouse_speed,cfg.mouse_acceleration,cfg.mouse_scroll_ms,cfg.stats_overlay);
#endif
    started = plat_now_ms();
#ifdef _XBOX
    launch_watch_started=first_media_since=started;
#endif
    last_network_ms = started - 1000;
    adaptation.started=started;
    plat_diagnostics_checkpoint("Streaming active; no clean return recorded yet\n");
    plat_diagnostics_flush();
    input_stream_start();
#ifdef _XBOX
    if(cfg.diagnostic_log){
        video_get_stats(&capture_first);
        capture_first_complete=(uint32_t)perf_counter_read(PERF_C_VIDEO_FRAMES_COMPLETE);
        perf_capture_start(true);
    }
#endif
    while (!connection_terminated && !input_quit_requested()) {
#ifdef _XBOX
        if(cfg.diagnostic_log && perf_capture_tick()){video_get_stats(&capture_last);capture_closed=true;}
#endif
#ifdef _XBOX
        if(launch_active())art_launch_tick();else {launch_collect();art_drain();}
        if(launch_cancelled())break;
        if(!launch_has_video() && !plat_system_ui_active() && plat_now_ms()-first_media_since>=HOST_FIRST_MEDIA_MS){launch_timed_out=true;break;}
        if(plat_system_ui_active())first_media_since=plat_now_ms();
        if(launch_cover_timeout(&launch_watch_started,&launch_watch_video,plat_now_ms(),launch_active(),launch_has_video(),plat_system_ui_active())){launch_timed_out=true;break;}
#endif
        video_error=video_get_stream_error();
        if(video_error!=VIDEO_STREAM_OK)break;
        uint32_t now = plat_now_ms();
#ifdef _XBOX
        if(plat_system_ui_active() || launch_active()) {
            watchdog.armed=watchdog.warned=0;watchdog.level=0;
        } else if(now-last_watchdog_ms>=250) {
            last_watchdog_ms=now;
            video_get_progress(&progress);
            int was_warned=watchdog.warned;
            enum video_stall_kind old_kind=watchdog.kind;
            unsigned old_successes=watchdog.successes;
            unsigned old_level=watchdog.level;
            unsigned level=video_watchdog_tick(&watchdog,&progress,now);
            if(watchdog.warned && (!was_warned || old_kind!=watchdog.kind))
                cl_log("[VIDEO STALL] detected; stage=%s RX=%u assembled=%u submitted=%u decoded=%u queued=%u selected=%u uploaded=%u GPU=%u Present=%u/%u serial=%u slots=%u/%u\n",
                    video_stall_name(watchdog.kind),progress.count[VP_RX]-watchdog.baseline.count[VP_RX],
                    progress.count[VP_ASSEMBLED]-watchdog.baseline.count[VP_ASSEMBLED],
                    progress.count[VP_SUBMITTED]-watchdog.baseline.count[VP_SUBMITTED],
                    progress.count[VP_DECODED]-watchdog.baseline.count[VP_DECODED],
                    progress.count[VP_QUEUED]-watchdog.baseline.count[VP_QUEUED],
                    progress.count[VP_SELECTED]-watchdog.baseline.count[VP_SELECTED],
                    progress.count[VP_UPLOADED]-watchdog.baseline.count[VP_UPLOADED],
                    progress.count[VP_GPU_SUBMITTED]-watchdog.baseline.count[VP_GPU_SUBMITTED],
                    progress.count[VP_PRESENT_CALLED]-watchdog.baseline.count[VP_PRESENT_CALLED],
                    progress.count[VP_PRESENT_COMPLETED]-watchdog.baseline.count[VP_PRESENT_COMPLETED],
                    progress.frame_serial,progress.cached_ready,progress.cached_in_flight);
            if(watchdog.successes>old_successes)cl_log("[VIDEO STALL] recovered; level=%u\n",old_level);
            if(level) {
                if(old_level && old_level<4)watchdog.failures++;
                cl_log("[VIDEO STALL] recovery level=%u stage=%s age=%u ms\n",
                    level,video_stall_name(watchdog.kind),now-watchdog.last_present_ms);
                if(level==1)video_recover_frame_queue();
                else if(level==2 && (watchdog.kind==VS_RX || watchdog.kind==VS_ASSEMBLY || watchdog.kind==VS_DECODER)){
                    LiRequestIdrFrame();video_progress_note(VP_IDR_REQUESTED);
                }
                else if(level==3 && watchdog.kind==VS_DECODER)video_request_decoder_reset();
                else if(level==4 || level==5) {
                    /* There is no safe in-session GPU reset or public MCC video-only
                     * restart. Never release a texture with an outstanding fence. */
                    watchdog.failures++;
                    plat_log("[VIDEO STALL] recovery unavailable: GPU resources or MCC video lifecycle cannot be safely reset in place\n");
                } else if(level==6) {
                    bool safe=video_watchdog_reconnect_safe(&watchdog,&progress,now,video_reconnects)!=0;
                    if(safe){watchdog_reconnect=true;video_reconnects++;break;}
                    watchdog.failures++;
                    plat_log("[VIDEO STALL] final failure; automatic reconnect unsafe or already attempted\n");
                }
            }
        }
#endif
        if ((vo.stats_overlay || cfg.history_enabled || cfg.adaptive_quality) && now - last_network_ms >= 1000) {
            uint32_t rtt = 0, variance = 0;
            bool valid = LiGetEstimatedRttInfo(&rtt, &variance);
            video_set_network_stats(rtt, variance, valid, LiGetPendingVideoFrames(), LiGetPendingAudioDuration());
            last_network_ms = now;
            if(cfg.adaptive_quality) {
                struct video_stats measured;video_get_stats(&measured);
                struct perf_pressure pressure;perf_pressure_read(&pressure);
                struct adaptive_evidence evidence={0};
                evidence.network_valid=pressure.valid && pressure_previous.valid;
                evidence.recovered=pressure.recovered-pressure_previous.recovered;
                evidence.missing=pressure.missing-pressure_previous.missing;
                evidence.lost=pressure.lost-pressure_previous.lost;
                evidence.overflows=pressure.overflows-pressure_previous.overflows;
                evidence.queue=(unsigned)LiGetPendingVideoFrames();evidence.decode_us=measured.avg_decode_us;
                evidence.fps=cfg.fps;evidence.refresh_ms=cfg.refresh_interval_ms;
                evidence.suspended=plat_system_ui_active();pressure_previous=pressure;
                int reason=adaptive_stream_observe(&adaptation,now,&evidence);
                if(reason) {adapt_reason=reason;plat_log(adaptive_stream_advice(reason));}
            }
        }
        plat_sleep_ms(50);
    }
    video_error=video_get_stream_error();
    bool remote_terminated=connection_terminated;
#ifdef _XBOX
    video_get_progress(&last_video_progress);
    last_video_watchdog=watchdog;
    last_video_progress_at_ms=plat_now_ms();
#endif
    local_exit = input_quit_requested() && !connection_terminated && video_error==VIDEO_STREAM_OK;
#ifdef _XBOX
    if(launch_cancelled())local_exit=true;
#endif
    plat_log("[STREAM] Disconnect requested\n");
    plat_shutdown_stage("Stopping controller forwarding\n");
    perf_mark(PERF_STOP_BEGIN);
#ifdef _XBOX
    if(cfg.diagnostic_log && !capture_closed){perf_capture_close();video_get_stats(&capture_last);capture_closed=true;}
#endif
    input_stream_stop();
    plat_log("[STREAM] Input forwarding stopped\n");
    elapsed = plat_now_ms() - started;
    plat_shutdown_stage("Stopping Moonlight transport\n");
    plat_diagnostics_flush();
    LiStopConnection();
    plat_log("[STREAM] Moonlight session terminated; video, audio and decoder stopped\n");
#ifdef _XBOX
    /* Final counters include work completed while transport workers drained.
     * Keep the earlier snapshot if teardown itself never returns. */
    video_get_progress(&last_video_progress);
    last_video_progress_at_ms=plat_now_ms();
    launch_end();
#endif
    perf_mark(PERF_RETURN_MENU);
    perf_flush();
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    plat_connection_trace_flush();
    plat_shutdown_stage("Transport stopped; returning to Moonlight\n");
    ui_suspended = false;
    plat_diagnostics_checkpoint(local_exit ? "Clean local return to Moonlight\n" : "Stream ended; see termination error in log\n");
    plat_diagnostics_flush();

#ifdef _XBOX
    if(audio_fallback_reason())plat_log(audio_fallback_reason());
#endif
    save_session_report(elapsed);
    save_video_stall_report(video_error,watchdog_reconnect?"bounded_video_reconnect":
        local_exit?"local_exit":remote_terminated?"remote_termination":
        video_error?"video_error":"host_or_user_exit");
#ifdef _XBOX
    if(cfg.diagnostic_log)save_latency_capture(&capture_first,&capture_last,capture_first_complete);
#endif
    record_session(app_id,app_title,elapsed);
#ifdef _XBOX
    if(cfg.diagnostic_log && cfg.stats_overlay)plat_archive_session_reports();
    if(launch_timed_out){message(ICON_ERROR,"No usable video","The opening timed out without usable video. Check the PC and reconnect.");stream_return_home=true;return false;}
#endif
    if(video_error!=VIDEO_STREAM_OK) {
        message(ICON_ERROR,"Video stream stopped",video_error==VIDEO_STREAM_UNSUPPORTED_SIZE?
            "The game changed to a resolution above 1920x1080 or an invalid size. Set the PC game to 1080p or lower, then reconnect.":
            "Not enough resources to display the video. The connection was closed safely; reconnect with a lower resolution.");
        stream_return_home=true;
        return false;
    }
    if(adapt_reason)message(ICON_INFO,"Next-session recommendation",adaptive_stream_advice(adapt_reason));
    if(watchdog_reconnect) {
        /* Teardown is complete. Reconnect only after explicit controller approval. */
        return confirm_action("Video stalled","The session stopped safely. Reconnect with the current settings?","Reconnect");
    }
    if (local_exit) {
        plat_log("[UI] Returning to MoonX360\n");
        stream_return_home = true;
        return false;
    }
    return show_stream_stats(elapsed);
}

/* One synchronous lifetime surrounds every exit, including preflight/cancel.
 * LiStopConnection drains transport/render and termination callbacks first. */
static bool stream_session(int app_id,const char *app_title)
{
    unsigned generation=++session_generation;
    plat_atomic_store(&task_cancel,0);task_was_cancelled=task_timed_out=false;
    task_interrupt_transport=false;gs_set_request_cancel(NULL);
    server.cancel=NULL;server.wake_cancel=NULL;
    connection_terminated=false;termination_error=0;plat_atomic_store(&connection_poor,0);
    cl_log("[SESSION] generation=%u host=%s app=%d state=begin cancel=0\n",generation,host_key(),app_id);
    char freeze_stage[128];
    snprintf(freeze_stage,sizeof(freeze_stage),"[FREEZE] session generation=%u app=%d start cancel=0\n",generation,app_id);
    plat_diagnostics_checkpoint(freeze_stage);
    bool retry=stream_once(app_id,app_title);
    cl_log("[SESSION] generation=%u host=%s app=%d state=stopped cancel=%d retry=%d error=%d\n",generation,host_key(),app_id,plat_atomic_load(&task_cancel),retry,termination_error);
    gs_stream_reset(&server);
    plat_log("[STREAM] Resources released\n");
    plat_atomic_store(&task_cancel,0);task_was_cancelled=task_timed_out=false;
    task_interrupt_transport=false;gs_set_request_cancel(NULL);ui_suspended=false;
    connection_terminated=false;termination_error=0;plat_atomic_store(&connection_poor,0);
#ifdef _XBOX
    launch_connecting=false;plat_atomic_store(&launch_handoff,0);
#endif
    return retry;
}

struct switch_job {
    struct gs_server host;
    int previous_app,target_app;
    bool confirmed,ok;
    char error[256];
};
static void *switch_task(void *arg)
{
    struct switch_job *j=(struct switch_job*)arg;
    static struct gs_app listed[MAX_APPS]; /* worker is joined before reuse */
    j->host.cancel=&task_cancel;
    task_state(HOST_FETCHING_APPS);
    int count=gs_applist(&j->host,listed,MAX_APPS);
    bool found=false;for(int i=0;i<count;i++)if(listed[i].id==j->target_app)found=true;
    if(!found){snprintf(j->error,sizeof(j->error),"%s",count<0?gs_error():"This app is no longer listed by the selected PC. Refresh the library.");return NULL;}
    if(j->confirmed) {
        task_state(HOST_SWITCHING);
        if(!gs_switch_app(&j->host,j->previous_app,j->target_app)) {
            snprintf(j->error,sizeof(j->error),"%s",gs_error());return NULL;
        }
        /* Revalidate after termination: a library entry can be removed on PC. */
        task_state(HOST_FETCHING_APPS);count=gs_applist(&j->host,listed,MAX_APPS);
        found=false;for(int i=0;i<count;i++)if(listed[i].id==j->target_app)found=true;
        if(!found){snprintf(j->error,sizeof(j->error),"%s",count<0?gs_error():"The selected app is no longer available. Refresh the library.");return NULL;}
    }
    j->ok=!plat_atomic_load(&task_cancel);return NULL;
}
static bool prepare_selected_app(int app_id)
{
    /* One synchronous menu operation, with HTTP owned by the existing worker.
     * No input from Library/Home/Aurora is dispatched until it has joined. */
    discovery_pause();refresh_server();
    if(task_was_cancelled || task_start_failed)return false;
    if(!server_ok){if(!aurora_direct_active)recover_host_ui();return false;}
    if(!server.paired) {
        if(aurora_direct_active)return false; /* preserve Direct Launch pairing chooser */
        do_pair();
        if(task_was_cancelled || !server.paired)return false;
        refresh_server();
        if(task_was_cancelled || !server_ok || !server.paired)return false;
    }
    struct switch_job job;memset(&job,0,sizeof(job));job.host=server;
    job.previous_app=server.current_game;job.target_app=app_id;
    job.host.rtsp_session_url=NULL;job.host.info.rtspSessionUrl=NULL;
    job.host.info.address=job.host.address;job.host.info.serverInfoAppVersion=job.host.app_version;
    job.host.info.serverInfoGfeVersion=job.host.gfe_version;
    if(server.current_game && server.current_game!=app_id) {
        int choice=0;
        for(;;) {
            ui_draw_switch_confirm(choice);ui_present();int key=wait_button();
            if(key&B_FLAG)return false;
            if(key&(LEFT_FLAG|UP_FLAG))choice=0;
            if(key&(RIGHT_FLAG|DOWN_FLAG))choice=1;
            if(key&A_FLAG){if(!choice)return false;break;}
        }
        job.confirmed=true;
    }
    run_busy(job.confirmed?"Switching application":"Checking application",
        job.confirmed?"Waiting for the PC to end the previous session.":"Validating the app on the selected PC.",switch_task,&job);
    bool ok=job.ok && !task_was_cancelled && !task_timed_out && !task_start_failed &&
        !strcmp(server.uuid,job.host.uuid) && !strcmp(server.address,job.host.address);
    if(ok)server.current_game=job.host.current_game;
    if(!ok && !task_was_cancelled)message(ICON_ERROR,"Couldn't start app",job.error[0]?job.error:"The operation timed out or the selected PC changed. Refresh and try again.");
    gs_server_free(&job.host);return ok;
}
#ifdef _XBOX
static void offer_stream_environment(void)
{
    int link=plat_network_link();char info[256],mode[160];
    plat_display_info(mode,sizeof(mode));
    snprintf(info,sizeof(info),"[ENV] console_link=%s; host_path=unknown; physical=%s; crt_output_status=%d\n",
        console_link_name(link),mode,plat_crt_output_status());plat_log(info);
    if(link==CONSOLE_LINK_WIRELESS && config_video_preset(&cfg)!=CONFIG_PROFILE_WIRELESS) {
        struct ui_setting rows[]={
            {"Keep current profile","Selected","No saved settings will change."},
            {"Wireless Stable","720p30 / 6 Mbps","Use for this session: fast H.264, 1024-byte packets, VSync and 5-second refresh."}};
        int choice=0;
        for(;;) {
            const int kinds[]={UI_OPTION_ACTION,UI_OPTION_ACTION};
            ui_draw_settings_options("Wireless Xbox link",rows,kinds,2,choice);ui_present();int key=wait_button();
            if(key&B_FLAG)break;
            if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
            if(key&A_FLAG){if(choice)config_select_factory(&cfg,CONFIG_PROFILE_WIRELESS);break;}
        }
    }

}
#endif
static void stream(int app_id, const char *app_title)
{
    stream_return_home=false;
    char selected_title[64];history_text(selected_title,sizeof(selected_title),app_title);
    if(!prepare_selected_app(app_id))return;
    struct config requested=cfg;
    /* Stream profiles are gone: saved profile files and per-game bindings are ignored. */
#ifdef _XBOX
    offer_stream_environment();
#endif
    adaptive_reconnects=0;
    video_reconnects=0;
    char stable_title[64];history_text(stable_title,sizeof(stable_title),selected_title);
    while (stream_session(app_id, stable_title)) {
#ifdef _XBOX
        if(input_close_app_requested())break;
#endif
        /* Fully stopped transport; the next attempt owns its entire launch UI. */
    }
    cfg=requested; /* adaptation never overwrites the saved/manual preference */
    if(!aurora_direct_active)remember_played_art(app_id);
#ifdef _XBOX
    if(input_close_app_requested()) {
        if(server.current_game) {
            bool ok=false;
            run_busy("Stopping app",stable_title,quit_task,&ok);
            if(ok){server.current_game=0;refresh_server();}
            else message(ICON_ERROR,"Couldn't stop app",gs_error());
        }
        stream_return_home=true;
    }
#endif
}

#ifdef _XBOX
struct identity_job { bool ok; };
static void *identity_task(void *arg);
static void draw_splash_task(void *ctx,uint32_t t);
static bool aurora_direct_choice(const char *reason)
{
    struct ui_setting rows[]={
        {"Open MoonX360","A","Open the normal Home and library."},
        {"Return to Dashboard","B","Disconnect and close MoonX360."}};
    int selected=0;
    for(;;) {
        ui_draw_settings_page(reason,rows,2,selected);ui_present();
        int key=wait_button();
        if(key&B_FLAG)return false;
        if(key&UP_FLAG || key&DOWN_FLAG)selected=!selected;
        if(key&A_FLAG)return selected==0;
    }
}
static bool aurora_direct_execute(void)
{
    plat_direct_launch_stage("direct execute begin");
    struct config before=cfg;
    bool found=false;
    char line[256];
    snprintf(line,sizeof(line),"[Aurora] DirectLaunch detected hostId=%s appId=%d profile=%s\n",
             aurora_direct_data.host_id,aurora_direct_data.app_id,
             aurora_direct_data.profile_id[0]?aurora_direct_data.profile_id:"game/current");plat_log(line);
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].uuid[0] &&
        wake_identity(aurora_direct_data.host_id,hosts.hosts[i].uuid)) {
        snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);
        snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[i].uuid);
        found=true;break;
    }
    if(!found){plat_direct_launch_stage("saved host not found");cfg=before;return aurora_direct_choice("Saved host not found");}
    plat_direct_launch_stage("saved host selected");
    if(aurora_direct_data.profile_id[0]) {
        bool applied=false;
        const char *token=aurora_direct_data.profile_id;
        if(!strncmp(token,"factory:",8) && token[8]>='0' && token[8]<='9' && !token[9]) {
            int preset=token[8]-'0';
            if(preset<CONFIG_PROFILE_COUNT){config_select_factory(&cfg,preset);applied=true;}
        } else if(!strncmp(token,"user:",5)) {
            struct user_profiles p;memset(&p,0,sizeof(p));
            if(config_profiles_load(&p))for(int i=0;i<p.count;i++)
                if(!strcmp(p.items[i].name,token+5))applied=config_profiles_apply(&p,i,&cfg);
        }
        if(!applied){plat_log("[Aurora] Shortcut profile missing; using Smooth\n");config_select_factory(&cfg,CONFIG_PROFILE_SMOOTH);}
    } else {
        errno=0;char *bindings=storage_read("game-bindings.tsv",NULL);
        bindings_decode(&game_bindings,bindings);free(bindings);
    }
    cfg.launch_cover_ms=0;cfg.launch_animation=false;
    char *history=storage_read("sessions.tsv",NULL);history_decode(&session_history,history);free(history);
    plat_diagnostics_configure(cfg.diagnostic_log);ui_set_exit_shortcut(cfg.quit_combo);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);
    ui_draw_splash("Connecting to Gaming PC...",plat_now_ms());ui_present();
    plat_direct_launch_stage("crypto init begin");
    if(!crypto_init()){cfg=before;return aurora_direct_choice("Crypto init failed");}
    struct identity_job ij;ij.ok=false;
    run_task(identity_task,&ij,draw_splash_task,(void*)"Preparing this console's client certificate...");
    have_identity=ij.ok;
    if(!have_identity){cfg=before;return aurora_direct_choice("Pairing certificate unavailable");}
    plat_direct_launch_stage("client identity ready");
    gs_init(&identity);
    plat_log("[Aurora] host selected; launching stream\n");
    plat_prepare_video();
    plat_direct_launch_stage("stream begin");
    stream(aurora_direct_data.app_id,aurora_direct_data.title);
    plat_direct_launch_stage("stream returned");
    cfg=before;
    if(app_exit_pending){plat_exit_to_dashboard();return false;}
    if(!server_ok)return aurora_direct_choice(server_error[0]?server_error:"Host offline");
    if(!server.paired)return aurora_direct_choice("This PC is not paired with MoonX360");
    return aurora_direct_choice("Direct Launch ended");
}
#endif

/* ------------------------------------------------------------ apps */

static volatile int art_cancel,art_request=-1,art_ready=-1,art_streaming,art_io_cancel;
static uint32_t *art_result;
static volatile int art_finished,art_persist,art_serial;
static const uint32_t *art_persist_pixels;
static bool art_aborted;
static bool art_network,art_disk_hit;
static uint32_t art_fetched;
static struct cover_disk_cache art_disk;
static bool art_persistent_enabled=true;
static bool art_host_online=true;
static int art_budget_mb=128;
static uint32_t art_memory_hits,art_disk_hits,art_downloads,art_failures,art_stale_used;
static int art_version;
static unsigned art_context;
static struct ui_cover_cache art_cache;
static struct ui_cover_key opening_art_key;
static bool opening_art_pin;
static int opening_art_id;
struct art_work {struct ui_cover_key key;char host_identity[96];struct gs_server host;unsigned context;int slot,protocol_app;bool disk,network,stale,persist,priority;};
static struct art_work art_job;
static void art_key(struct ui_cover_key *key,int app)
{
    memset(key,0,sizeof(*key));snprintf(key->host,sizeof(key->host),"%s",host_key());
    key->app=app;ui_art_size(&key->w,&key->h);
}
static const char *home_key(void)
{
    static char key[64];const char *host=host_key();
    if(strlen(host)<sizeof(key))snprintf(key,sizeof(key),"%s",host);
    else {unsigned a=2166136261u,b=0x9e3779b9u;for(const unsigned char *p=(const unsigned char*)host;*p;p++){a=(a^*p)*16777619u;b=(b^*p)*2246822519u;}snprintf(key,sizeof(key),"host:%08x:%08x",a,b);}
    return key;
}
static void art_sync_views(void)
{
    for(int i=0;i<MAX_APPS;i++) {
        uint32_t *pixels=NULL;uint32_t generation=0;
        if(i<app_count){struct ui_cover_key key;art_key(&key,apps[i].id);int slot=ui_cover_find(&art_cache,&key);
            if(slot>=0){pixels=art_cache.items[slot].pixels;generation=art_cache.items[slot].generation;}}
        if(app_art[i]!=pixels || art_generation[i]!=generation)art_version++;
        app_art[i]=pixels;art_generation[i]=generation;
    }
}
static void art_memory(void)
{
    unsigned count=0,bytes=0;
    for(int i=0;i<UI_COVER_LIMIT;i++)if(art_cache.items[i].pixels){count++;bytes+=art_cache.items[i].key.w*art_cache.items[i].key.h*4;}
    ui_draw_cover_memory(count,bytes);
}
static void art_drain(void)
{
    if(plat_atomic_load(&art_finished)) {
        if(art_job.slot>=0 && art_job.slot<UI_COVER_LIMIT && ui_cover_same(&art_cache.items[art_job.slot].key,&art_job.key))
            art_cache.items[art_job.slot].inflight=false;
        plat_atomic_store(&art_finished,0);plat_atomic_store(&art_request,-1);
    }
    int completed=plat_atomic_load(&art_ready);if(completed<0)return;
    struct art_work job=art_job;uint32_t *pixels=art_result;art_result=NULL;
    bool network=art_network,disk=art_disk_hit;uint32_t fetched=art_fetched,now=plat_now_ms();
    /* Snapshot request identity before releasing the worker's publication slot. */
    /* Keep the mailbox occupied until the worker has finished persistence. */
    /* Also remember failures for results made stale by a host switch. */
    if(network && !art_aborted)ui_cover_attempt(&art_cache,&job.key,now,pixels!=NULL);
    if(disk)art_disk_hits++;
    if(network && !art_aborted){if(pixels)art_downloads++;else {art_failures++;if(job.stale)art_stale_used++;}}
    if(job.context!=art_context || strcmp(job.host_identity,host_key())) {
        if(job.slot>=0 && ui_cover_same(&art_cache.items[job.slot].key,&job.key))art_cache.items[job.slot].inflight=false;
        free(pixels);plat_atomic_store(&art_ready,-1);return;
    }
    ui_drop_main_cache();
    bool has_result=pixels!=NULL;
    bool published=ui_cover_publish(&art_cache,job.slot,&job.key,pixels,now);
    if(published)art_version++;
    /* Prevent eviction or refresh while the worker reads the published pixels.
     * No extra full-size allocation; UI owns them after publication. */
    art_cache.items[job.slot].inflight=true;
    if(art_aborted) {art_cache.items[job.slot].disk_checked=false;art_cache.items[job.slot].attempt=false;}
    art_persist_pixels=has_result?art_cache.items[job.slot].pixels:NULL;
    plat_atomic_store(&art_persist,has_result && network && job.persist && !art_aborted?1:0);
    if(disk && pixels)art_cache.items[job.slot].updated=fetched;
    art_sync_views();art_memory();
    plat_atomic_store(&art_ready,-1);
}
static void *art_loader(void *arg)
{
    (void)arg;int handled=-1;
    while(!plat_atomic_load(&art_cancel)) {
        int slot=plat_atomic_load(&art_request);int serial=plat_atomic_load(&art_serial);
        if(slot<0 || serial==handled || plat_atomic_load(&art_ready)>=0 || plat_atomic_load(&art_finished)){plat_sleep_ms(4);continue;}
        /* Immutable host/app/size/context, never an index into mutable apps[]. */
        struct art_work job=art_job;handled=serial;
        unsigned char *png=NULL;size_t len=0;uint32_t *scaled=NULL;
        bool network=false,disk=false;uint32_t loaded=0;
        if(job.disk && !plat_atomic_load(&art_streaming) && !plat_atomic_load(&art_cancel)) {scaled=cover_disk_read(&art_disk,storage_dir(),&job.key,plat_now_ms(),&loaded);disk=scaled!=NULL;}
        if(job.disk && perf_enabled())cl_log("[ART] app=%d disk_hit=%d\n",job.protocol_app,disk);
        if(!scaled && job.network && !plat_atomic_load(&art_cancel) && !plat_atomic_load(&art_streaming)) {
            network=true;uint64_t fetched=perf_enabled()?perf_clock():0;
            bool available=gs_app_art(&job.host,job.protocol_app,&png,&len);
            if(fetched)perf_record(PERF_COVER_HTTP,perf_clock()-fetched);
            bool allowed=available && cover_decode_allowed(png,len);
            if(allowed && !plat_atomic_load(&art_cancel) && !plat_atomic_load(&art_streaming))scaled=plat_decode_art(png,len,job.key.w,job.key.h);

            if(!scaled && job.stale)plat_log("[Artwork] refresh failed, keeping cached artwork\n");
            if(perf_enabled())cl_log("[ART] app=%d http=%d bytes=%u source=%d thumbnail=%d\n",job.protocol_app,available,(unsigned)len,allowed,scaled!=NULL);
        }
        free(png);
        if(plat_atomic_load(&art_cancel)){free(scaled);break;}
        art_aborted=plat_atomic_load(&art_io_cancel)!=0;
        if(art_aborted){free(scaled);scaled=NULL;}
        plat_atomic_store(&art_persist,0);
        art_network=network;art_disk_hit=disk;art_fetched=loaded;
        art_result=scaled;plat_atomic_store(&art_ready,slot);
        while(plat_atomic_load(&art_ready)>=0 && !plat_atomic_load(&art_cancel))plat_sleep_ms(4);
        if(plat_atomic_load(&art_cancel))break; /* unclaimed pixels are released after join */
        if(plat_atomic_load(&art_persist) && !plat_atomic_load(&art_streaming) && !plat_atomic_load(&art_io_cancel)) {
            bool stored=cover_disk_write(&art_disk,storage_dir(),&job.key,art_persist_pixels,plat_now_ms());
            if(perf_enabled())cl_log("[ART] app=%d disk_persist=%d after_publish=1\n",job.protocol_app,stored);
        }
        plat_atomic_store(&art_finished,1);
    }
    return NULL;
}
static void art_loader_start(void)
{
    if(art_worker)return;
    art_disk.budget_bytes=(size_t)art_budget_mb*1024u*1024u;
    plat_atomic_store(&art_cancel,0);art_worker=plat_thread_start(art_loader,NULL);
}
static void art_pause(bool pause){plat_atomic_store(&art_streaming,pause?1:0);if(pause)plat_atomic_store(&art_io_cancel,1);}
static bool art_request_app(int id,bool selected,bool evict)
{
    art_drain();
    if(selected && plat_atomic_load(&art_request)>=0 && art_job.protocol_app!=id && !art_job.priority)
        plat_atomic_store(&art_io_cancel,1);
    if(plat_atomic_load(&art_streaming) || plat_atomic_load(&art_request)>=0 || plat_atomic_load(&art_ready)>=0 || !art_worker)return false;
    struct ui_cover_key key;art_key(&key,id);int slot=ui_cover_find(&art_cache,&key);
    if(slot<0) {
        ui_drop_main_cache();slot=ui_cover_slot(&art_cache,&key,evict);if(slot<0)return false;
        uint32_t generation=0;const uint32_t *home=home_art_get(&home_art,home_key(),id,&generation);
        if(home) {
            struct ui_cover_entry *e=art_cache.items+slot;size_t bytes=(size_t)key.w*key.h*4;
            e->pixels=(uint32_t*)malloc(bytes);if(e->pixels){memcpy(e->pixels,home,bytes);e->generation=++art_cache.generation;art_version++;}
        }
        art_sync_views();art_memory();
    }
    struct ui_cover_entry *e=art_cache.items+slot;e->pinned=selected || (opening_art_pin && ui_cover_same(&key,&opening_art_key));if(selected || evict)e->lru=++art_cache.clock;
    if(e->pixels)art_memory_hits++;
    uint32_t now=plat_now_ms();bool disk=art_persistent_enabled && !strncmp(key.host,"uuid:",5) && !e->pixels && !e->disk_checked;
    bool network=art_host_online && ui_cover_retry(&art_cache,&key,now);
    if(!disk && (!network || !ui_cover_due(e,now)))return false;
    memset(&art_job,0,sizeof(art_job));art_job.key=key;snprintf(art_job.host_identity,sizeof(art_job.host_identity),"%s",host_key());art_job.slot=slot;art_job.context=art_context;
    art_job.protocol_app=id;art_job.priority=selected;
    art_job.host=server;art_job.host.cancel=&art_io_cancel;art_job.host.rtsp_session_url=NULL;art_job.host.info.rtspSessionUrl=NULL;
    art_job.disk=disk;
    art_job.network=network;art_job.stale=e->pixels!=NULL;
    art_job.persist=art_persistent_enabled && !strncmp(key.host,"uuid:",5);e->disk_checked=true;
    e->inflight=true;plat_atomic_store(&art_io_cancel,0);
    plat_atomic_store(&art_serial,(int)((unsigned)plat_atomic_load(&art_serial)+1));
    plat_atomic_store(&art_request,slot);return true;
}
static void art_update(const int *map,int count,int selected,int columns)
{
    art_drain();
    for(int i=0;i<UI_COVER_LIMIT;i++)art_cache.items[i].pinned=opening_art_pin && ui_cover_same(&art_cache.items[i].key,&opening_art_key);
    if(count<=0 || selected<0 || selected>=count)return;
    struct ui_cover_key key;art_key(&key,apps[map[selected]].id);int pinned=ui_cover_find(&art_cache,&key);
    if(pinned>=0)art_cache.items[pinned].pinned=true;
    int first=selected>=5?selected-4:0,n=count-first;if(n>6)n=6;
    (void)columns;
    for(int i=first;i<first+n;i++){art_key(&key,apps[map[i]].id);int slot=ui_cover_find(&art_cache,&key);if(slot>=0)art_cache.items[slot].lru=++art_cache.clock;}
    if(art_request_app(apps[map[selected]].id,true,true))return;
    for(int i=first;i<first+n;i++)if(i!=selected && art_request_app(apps[map[i]].id,false,true))return;
    /* Neighbor work only occupies free capacity; it never evicts useful images. */
    int start=first>=2?first-2:0,end=first+n+3;if(end>count)end=count;
    for(int i=start;i<end;i++)if((i<first || i>=first+n) && art_request_app(apps[map[i]].id,false,false))return;
}
static void remember_played_art(int id)
{
    opening_art_pin=false;art_pause(false);art_drain();
    for(int i=0;i<HOME_ART_LIMIT;i++)home_art.entries[i].pinned=false;
#ifndef _XBOX
    art_loader_start();
#endif
    struct ui_cover_key key;art_key(&key,id);int slot=ui_cover_find(&art_cache,&key);
    if(slot>=0 && art_cache.items[slot].pixels)home_art_remember(&home_art,home_key(),id,art_cache.items[slot].pixels,key.w,key.h,art_cache.items[slot].generation);
}
struct artwork_metadata_job {struct gs_server host;struct gs_app apps[MAX_APPS];int count;};
static void *applist_task(void *arg)
{
    struct artwork_metadata_job *job=(struct artwork_metadata_job*)arg;
    uint32_t begun=plat_now_ms();plat_log("[NET] app list start\n");
    task_state(HOST_FETCHING_APPS);job->host.cancel=&task_cancel;
    job->count=gs_applist(&job->host,job->apps,MAX_APPS);
    cl_log("[NET] app list done %u ms (apps=%d)\n",plat_now_ms()-begun,job->count);return NULL;
}
/* History persists the optional UUID itself, so retries after storage errors
 * are idempotent even when two host numeric application IDs swap. */
static void reconcile_app_ids(struct gs_app *next,int count)
{
    struct app_identity_map before,after;memset(&before,0,sizeof(before));memset(&after,0,sizeof(after));
    const char *host=host_key();char path[64];app_identity_path(path,host);
    errno=0;char *old=storage_read(path,NULL);int read_error=errno;
    bool writable=old?app_identity_decode(&before,host,old):read_error==ENOENT;
    free(old);if(!writable)memset(&before,0,sizeof(before));
    for(int i=0;i<count && after.count<APP_IDENTITY_MAX;i++)if(next[i].uuid[0]) {
        struct app_identity_entry *e=after.items+after.count++;e->id=next[i].id;strcpy(e->uuid,next[i].uuid);
    }
    if(!after.count)return;
    bool changed=false;
    for(int i=0;i<session_history.count;i++)if(!strcmp(session_history.records[i].host,host)) {
        struct session_record *r=session_history.records+i;
        if(!writable && !r->app_uuid[0])continue;
        if(!r->app_uuid[0])for(int j=0;j<before.count;j++)if(before.items[j].id==r->app_id){strcpy(r->app_uuid,before.items[j].uuid);changed=true;break;}
        for(int j=0;j<count;j++)if(next[j].uuid[0] && (r->app_uuid[0]?wake_identity(r->app_uuid,next[j].uuid):r->app_id==next[j].id)) {
            if(!r->app_uuid[0]){strcpy(r->app_uuid,next[j].uuid);changed=true;}
            if(r->app_id!=next[j].id){r->app_id=next[j].id;changed=true;}break;
        }
    }
    bool saved=true;
    if(changed){char text[SESSION_HISTORY_BYTES];size_t n=history_encode(&session_history,text,sizeof(text));saved=n && storage_write("sessions.tsv",text,n);}
    if(saved && writable){char text[APP_IDENTITY_BYTES];size_t n=app_identity_encode(&after,host,text,sizeof(text));if(n)storage_write(path,text,n);}
}
static void artwork_refresh_apps(const char *title,int *count)
{
    struct artwork_metadata_job job;memset(&job,0,sizeof(job));job.host=server;job.count=-1;
    char key[96];snprintf(key,sizeof(key),"%s",host_key());unsigned context=art_context;
    run_busy(title,NULL,applist_task,&job);*count=-1;
    if(task_was_cancelled || context!=art_context || strcmp(key,host_key()))return;
    if(job.count<0){app_cache.valid=false;return;}
    /* Only the menu publishes metadata/views. Same-host refresh retains artwork,
     * cooldowns and outstanding immutable requests; only host changes cancel them. */
    reconcile_app_ids(job.apps,job.count);
    server.metadata.caps.stable_app_uuid=job.host.metadata.caps.stable_app_uuid;
    memcpy(apps,job.apps,(size_t)job.count*sizeof(apps[0]));app_count=job.count;
#ifdef _XBOX
    if(!app_catalog_save(key,apps,app_count))plat_log("[Artwork] app catalog unavailable; library still works online\n");
#endif
    art_sync_views();art_version++;app_list_cache_store(&app_cache,key,plat_now_ms());*count=job.count;
}
#ifdef _XBOX
struct aurora_profile_option { char token[80],label[64]; };
static int aurora_profile_options(struct aurora_profile_option out[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX])
{
    int n=0;memset(out,0,sizeof(*out)*(CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX));
    snprintf(out[n++].label,64,"Use game/current profile");
    for(int i=1;i<CONFIG_PROFILE_COUNT;i++) {
        snprintf(out[n].token,80,"factory:%d",i);
        snprintf(out[n++].label,64,"%s",config_preset_name(i));
    }
    struct user_profiles p;memset(&p,0,sizeof(p));
    if(config_profiles_load(&p))for(int i=0;i<p.count;i++) {
        snprintf(out[n].token,80,"user:%s",p.items[i].name);
        snprintf(out[n++].label,64,"%s",p.items[i].name);
    }
    return n;
}
static const char *aurora_profile_label(const char *token)
{
    static char label[64];
    struct aurora_profile_option options[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int n=aurora_profile_options(options);
    for(int i=0;i<n;i++)if(!strcmp(options[i].token,token)){
        snprintf(label,sizeof(label),"%s",options[i].label);return label;
    }
    return token[0]?"Missing profile (Smooth fallback)":"Use game/current profile";
}
static void aurora_choose_profile(char token[80])
{
    struct aurora_profile_option options[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
    int n=aurora_profile_options(options),selected=0;
    for(int i=0;i<n;i++)if(!strcmp(options[i].token,token))selected=i;
    for(;;) {
        struct ui_setting rows[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        int kinds[CONFIG_PROFILE_COUNT+CONFIG_USER_PROFILE_MAX];
        for(int i=0;i<n;i++){rows[i].label=options[i].label;rows[i].value=!strcmp(options[i].token,token)?"Selected":"Use";rows[i].help="Store only the profile identifier; later edits are used at launch.";}
        for(int i=0;i<n;i++)kinds[i]=UI_OPTION_ACTION;
        ui_draw_settings_options("Shortcut profile",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(key&A_FLAG){snprintf(token,80,"%s",options[selected].token);return;}
    }
}
static bool aurora_confirm(const char *title,const char *detail)
{
    struct ui_setting rows[]={{"No","Keep shortcuts",detail},{"Yes","Delete",detail}};
    int sel=0;
    for(;;){ui_draw_settings_page(title,rows,2,sel);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&UP_FLAG || key&DOWN_FLAG)sel=!sel;
        if(key&A_FLAG)return sel==1;}
}
static void artwork_cache_menu(void)
{
    stop_art_loader(&art_worker);cover_disk_init(&art_disk,storage_dir());
    int selected=0;
    for(;;) {
        char size[24],usage[48],stats[128];
        snprintf(size,sizeof(size),"%d MB",cfg.artwork_cache_mb);
        snprintf(usage,sizeof(usage),"%u KB / %d MB",(unsigned)(art_disk.bytes/1024),cfg.artwork_cache_mb);
        snprintf(stats,sizeof(stats),"RAM %u  Disk %u  Net %u  Fail %u  Stale %u",
            (unsigned)art_memory_hits,(unsigned)art_disk_hits,(unsigned)art_downloads,
            (unsigned)art_failures,(unsigned)art_stale_used);
        struct ui_setting rows[]={
            {"Persistent Artwork Cache",cfg.artwork_cache_enabled?"On":"Off","Keep validated Sunshine thumbnails on disk between launches."},
            {"Cache Size",size,"Disk limit; memory stays limited to visible and recent covers."},
            {"Refresh Artwork","Refresh","Recheck visible artwork in the background when the library opens."},
            {"Clear Artwork Cache","Confirm","Delete only moonlight/cache/artwork files. Pairing, profiles and shortcuts stay."},
            {"Cache Usage",usage,"Validated thumbnail cache on this storage device."},
            {"Diagnostics",stats,"Memory hits, disk hits, downloads, failures and stale artwork used."}};
        const int kinds[]={UI_OPTION_TOGGLE,UI_OPTION_CYCLE,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_INFO,UI_OPTION_INFO};
        ui_draw_settings_options("Artwork Cache",rows,kinds,6,selected);ui_present();int key=wait_button();
        if(key&B_FLAG){art_pause(false);art_loader_start();return;}
        if(key&UP_FLAG)selected=(selected+5)%6;if(key&DOWN_FLAG)selected=(selected+1)%6;
        if(!(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)))continue;
        if(selected<=1){struct config next=cfg;
            if(selected==0)next.artwork_cache_enabled=!next.artwork_cache_enabled;
            else next.artwork_cache_mb=next.artwork_cache_mb==32?64:next.artwork_cache_mb==64?128:32;
            if(!config_save(&next)){message(ICON_ERROR,"Artwork settings not saved","Check MoonX360 storage permissions.");continue;}
            stop_art_loader(&art_worker);cfg=next;art_persistent_enabled=cfg.artwork_cache_enabled;art_budget_mb=cfg.artwork_cache_mb;
            if(art_persistent_enabled && !cover_disk_trim(&art_disk,storage_dir(),(size_t)art_budget_mb*1024u*1024u))
                plat_log("[Artwork] cache trim unavailable\n");
            for(int i=0;i<UI_COVER_LIMIT;i++)art_cache.items[i].disk_checked=false;
        } else if(selected==2){
            for(int i=0;i<UI_COVER_LIMIT;i++)if(art_cache.items[i].used)art_cache.items[i].refresh=true;
            message(ICON_INFO,"Artwork refresh queued","Visible covers will refresh when the library opens.");
        } else if(selected==3){
            struct ui_setting confirm[]={{"Cancel","Keep artwork","No files are removed."},
                {"Clear","Delete artwork cache","Only moonlight/cache/artwork is cleared."}};
            int choice=0;for(;;){ui_draw_settings_page("Clear Artwork Cache?",confirm,2,choice);ui_present();int answer=wait_button();
                if(answer&B_FLAG)break;if(answer&(UP_FLAG|DOWN_FLAG))choice=!choice;
                if(answer&A_FLAG){if(choice){stop_art_loader(&art_worker);
                    bool ok=cover_disk_clear(&art_disk,storage_dir());
                    ui_cover_dispose(&art_cache);art_sync_views();
                    message(ok?ICON_CHECK:ICON_ERROR,"Artwork cache",ok?"Cached artwork cleared.":"Some artwork files could not be removed.");}
                    break;}}
        }
    }
}
static bool aurora_browse_path(const char *title,char out[160],int mode)
{
    char folder[160]="";
    if(out[0]) {
        char initial[160];
        if(aurora_path_normalize(initial,sizeof(initial),out,mode==AURORA_BROWSER_XEX)) {
            if(mode==AURORA_BROWSER_XEX)aurora_path_parent(initial);
            if(aurora_shortcut_folder_ready(initial))snprintf(folder,sizeof(folder),"%s",initial);
        }
    }
    int selected=0;
    for(;;) {
        struct aurora_browser_entry entries[AURORA_BROWSER_MAX];
        int count=folder[0]?aurora_browser_list(folder,mode,entries,AURORA_BROWSER_MAX):
                            aurora_browser_roots(entries,AURORA_BROWSER_MAX);
        if(count<0) {
            message(ICON_ERROR,"Folder unavailable",count==-2?"Too many items in this folder. Use manual path entry.":"This device or folder is no longer accessible.");
            folder[0]=0;selected=0;continue;
        }
        int actions=folder[0] && mode==AURORA_BROWSER_FOLDER?2:0;
        int n=count+actions;
        if(!n){
            if(!folder[0]){message(ICON_ERROR,"No storage devices","No accessible file mounts were found.");return false;}
            struct ui_setting empty[]={{"Empty folder",folder,"B back | Y roots"}};
            ui_draw_settings_page(title,empty,1,0);ui_present();int key=wait_button();
            if(key&Y_FLAG){folder[0]=0;selected=0;}else if(key&B_FLAG){if(!aurora_path_parent(folder))return false;selected=0;}
            continue;
        }
        if(selected>=n)selected=n-1;
        struct ui_setting rows[AURORA_BROWSER_MAX+2];int kinds[AURORA_BROWSER_MAX+2];
        if(actions){rows[0].label=!strcmp(title,"Select Aurora Folder")?"Select Aurora folder":"Select this folder";
                    rows[0].value=!strcmp(title,"Select Aurora Folder")?(aurora_shortcut_valid_aurora(folder)?"Aurora.xex found":"Aurora.xex missing"):folder;
                    rows[0].help="A select | X select folder | B back | Y roots";kinds[0]=UI_OPTION_ACTION;
                    rows[1].label="Create Folder";rows[1].value="Create";rows[1].help="A enter the new folder name with the Xbox keyboard.";kinds[1]=UI_OPTION_ACTION;}
        for(int i=0;i<count;i++){
            rows[i+actions].label=entries[i].name;rows[i+actions].value=entries[i].folder?"Folder >":mode==AURORA_BROWSER_IMAGE?"Select image":"Select XEX";
            rows[i+actions].help=entries[i].folder?"A open | X select folder | B back | Y roots":mode==AURORA_BROWSER_IMAGE?"A select image | B back | Y roots":"A select XEX | B back | Y roots";
            kinds[i+actions]=entries[i].folder?UI_OPTION_OPEN:UI_OPTION_ACTION;
        }
        ui_draw_settings_options(title,rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&Y_FLAG){folder[0]=0;selected=0;continue;}
        if(key&B_FLAG){if(!folder[0])return false;if(!aurora_path_parent(folder))folder[0]=0;selected=0;continue;}
        if(key&UP_FLAG)selected=(selected+n-1)%n;
        if(key&DOWN_FLAG)selected=(selected+1)%n;
        if((key&X_FLAG) && mode==AURORA_BROWSER_FOLDER && folder[0]){
            if(!aurora_shortcut_folder_ready(folder)){message(ICON_ERROR,"Folder unavailable","The selected folder is no longer accessible.");continue;}
            if(!strcmp(title,"Select Aurora Folder") && !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Aurora.xex missing","Select the folder containing a readable Aurora.xex with an XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(!(key&A_FLAG))continue;
        if(actions && selected==0){
            if(!aurora_shortcut_folder_ready(folder)){message(ICON_ERROR,"Folder unavailable","The selected folder is no longer accessible.");continue;}
            if(!strcmp(title,"Select Aurora Folder") && !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Aurora.xex missing","Select the folder containing a readable Aurora.xex with an XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(actions && selected==1){
            char name[64]="",created[160];int rc=aurora_browser_edit_name(name,sizeof(name));
            if(rc>0){if(aurora_browser_create_folder(folder,name,created,sizeof(created))){snprintf(folder,sizeof(folder),"%s",created);selected=0;}
                else message(ICON_ERROR,"Folder not created","Check the name, path length and device availability.");}
            else if(rc<0)message(ICON_ERROR,"Keyboard unavailable","Could not enter a folder name.");
            continue;
        }
        int index=selected-actions;char candidate[160];
        if(index<0 || index>=count)continue;
        if(!folder[0])snprintf(candidate,sizeof(candidate),"%s:\\",entries[index].name);
        else if(!aurora_path_join(candidate,sizeof(candidate),folder,entries[index].name)){
            message(ICON_ERROR,"Path too long","This path exceeds the shortcut path limit.");continue;
        }
        if(entries[index].folder){
            if(!aurora_shortcut_folder_ready(candidate)){message(ICON_ERROR,"Folder unavailable","The device or folder is no longer accessible.");continue;}
            snprintf(folder,sizeof(folder),"%s",candidate);selected=0;continue;
        }
        if(mode==AURORA_BROWSER_IMAGE){snprintf(out,160,"%s",candidate);return true;}
        if(mode==AURORA_BROWSER_AURORA_XEX){
            if(_stricmp(entries[index].name,"Aurora.xex") || !aurora_shortcut_valid_aurora(folder)){
                message(ICON_ERROR,"Invalid Aurora XEX","Select Aurora.xex with a readable XEX2 header.");continue;}
            snprintf(out,160,"%s",folder);return true;
        }
        if(!aurora_path_xex_name(entries[index].name) || !moonx_launch_path(candidate,sizeof(candidate))){
            message(ICON_ERROR,"Select default.xex","The MoonX360 main XEX must be named default.xex.");continue;
        }
        if(!aurora_shortcut_valid_xex(candidate)){
            message(ICON_ERROR,"Invalid Xbox 360 XEX","Selected file could not be opened or has no XEX2 header.");continue;
        }
        if(!aurora_shortcut_is_current_xex(candidate)){
            message(ICON_ERROR,"Different XEX selected","Select the default.xex of this running MoonX360 installation.");continue;
        }
        snprintf(out,160,"%s",candidate);return true;
    }
}
static void choose_wallpaper(void)
{
    char path[160]="";
    if(!aurora_browse_path("Choose wallpaper",path,AURORA_BROWSER_IMAGE))return;
    size_t bytes=0;unsigned char *encoded=wallpaper_read_file(path,&bytes);
    int width=0,height=0;uint32_t *pixels=wallpaper_decode(encoded,bytes,&width,&height);
    if(!pixels){free(encoded);message(ICON_ERROR,"Wallpaper not loaded","Select a valid PNG or JPEG up to 2048 x 2048 and 8 MiB.");return;}
    /* Commit verified encoded bytes before replacing the visible wallpaper. */
    if(!storage_write("home-wallpaper.png",encoded,bytes)) {
        free(pixels);free(encoded);message(ICON_ERROR,"Wallpaper not saved","Previous wallpaper preserved. Check storage availability.");return;
    }
    ui_home_set_user_wallpaper(pixels,width,height);free(pixels);free(encoded);
    cfg.ui_background=3;
    if(!config_save(&cfg))message(ICON_ERROR,"Settings not saved","Wallpaper saved; the background selection could not be saved.");
}
static void aurora_main_path_selected(const char *found)
{
    struct config defaults;config_defaults(&defaults);
    if(!strcmp(cfg.aurora_shortcuts_folder,defaults.aurora_shortcuts_folder)){
        char parent[160],sibling[160];snprintf(parent,sizeof(parent),"%s",found);
        if(aurora_path_parent(parent) && aurora_path_join(sibling,sizeof(sibling),parent,"Shortcuts"))
            snprintf(cfg.aurora_shortcuts_folder,sizeof(cfg.aurora_shortcuts_folder),"%s",sibling);
    }
    snprintf(cfg.aurora_main_xex,sizeof(cfg.aurora_main_xex),"%s",found);
    config_save(&cfg);
}
static bool aurora_detect_main(bool prompt)
{
    char found[160];
    if(aurora_shortcut_autodetect_main(found,sizeof(found),cfg.aurora_main_xex,cfg.aurora_shortcuts_folder)){
        char line[220];snprintf(line,sizeof(line),"[Aurora] Main XEX resolved: %s\n",found);plat_log(line);
        if(strcmp(found,cfg.aurora_main_xex))aurora_main_path_selected(found);
        return true;
    }
    {char line[220];snprintf(line,sizeof(line),"[Aurora] Main XEX auto-detect failed; saved=%s\n",cfg.aurora_main_xex);plat_log(line);}
    if(!prompt)return false;
    struct ui_setting rows[]={{"Select default.xex","Browse","Installation path could not be detected. A browse | B cancel"}};
    ui_draw_settings_page("MoonX360 path not detected",rows,1,0);ui_present();
    for(;;){int key=wait_button();if(key&B_FLAG)return false;
        if(key&A_FLAG){char path[160];snprintf(path,sizeof(path),"%s",cfg.aurora_main_xex);
            if(!aurora_browse_path("Select MoonX360 XEX",path,AURORA_BROWSER_XEX))return false;
            aurora_main_path_selected(path);return true;}}
}
static bool aurora_require_main(void)
{
    if(aurora_shortcut_valid_xex(cfg.aurora_main_xex) && aurora_shortcut_is_current_xex(cfg.aurora_main_xex))return true;
    if(aurora_detect_main(false))return true;
    char detail[320];snprintf(detail,sizeof(detail),"MoonX360 XEX %s:\n%s\nA - Select XEX     B - Cancel",
        aurora_shortcut_valid_xex(cfg.aurora_main_xex)?"does not match this installation":"not found or invalid",cfg.aurora_main_xex);
    struct ui_setting rows[]={{"Select XEX","Browse",detail},{"Cancel","Back",detail}};int selected=0;
    for(;;){ui_draw_settings_page("Shortcut not created",rows,2,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&(UP_FLAG|DOWN_FLAG))selected=!selected;
        if(key&A_FLAG){if(selected)return false;
            char path[160];snprintf(path,sizeof(path),"%s",cfg.aurora_main_xex);
            if(aurora_browse_path("Select MoonX360 XEX",path,AURORA_BROWSER_XEX)){aurora_main_path_selected(path);return true;}
            return false;}}
}
static void aurora_path_menu(int which)
{
    char *path=which==0?cfg.aurora_main_xex:which==1?cfg.aurora_shortcuts_folder:cfg.aurora_path;
    const char *title=which==0?"MoonX360 XEX Path":which==1?"Shortcuts Folder":"Aurora Path";
    int selected=0;
    for(;;){
        struct ui_setting rows[5];int count=0;
        rows[count].label="Browse";rows[count].value=path;rows[count++].help="Navigate with the controller. X selects the current folder.";
        if(which!=1){rows[count].label=which==0?"Auto-detect MoonX360 Path":"Auto-detect Aurora";
            rows[count].value="Detect";rows[count++].help="Known paths, then a bounded search. B cancels.";}
        if(which==2){rows[count].label="Select Aurora.xex";rows[count].value="Browse";
            rows[count++].help="Find Aurora.xex; its parent folder is saved.";}
        rows[count].label="Edit manually";rows[count].value="Keyboard";rows[count++].help="Advanced fallback for a drive path.";
        rows[count].label="Reset to default";rows[count].value="Reset";rows[count++].help="Restore the original configured path.";
        ui_draw_settings_page(title,rows,count,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+count-1)%count;if(key&DOWN_FLAG)selected=(selected+1)%count;
        if(!(key&A_FLAG))continue;
        if(selected==0){if(which==0){char choice[160];snprintf(choice,sizeof(choice),"%s",path);
                if(aurora_browse_path("Select MoonX360 XEX",choice,AURORA_BROWSER_XEX))aurora_main_path_selected(choice);}
            else if(aurora_browse_path(which==1?"Select Shortcuts Folder":"Select Aurora Folder",path,AURORA_BROWSER_FOLDER))config_save(&cfg);}
        else if(selected==1 && which!=1){
            if(which==0){if(!aurora_detect_main(false))message(ICON_INFO,"Path not detected","Browse to this installation's default.xex.");}
            else {char found[160];snprintf(found,sizeof(found),"%s",path);
                int detected=aurora_shortcut_detect_aurora(found,sizeof(found));
                if(detected<0)message(ICON_INFO,"Aurora search cancelled","No path was changed.");
                else if(!detected)message(ICON_INFO,"Aurora not detected","No valid Aurora.xex found within the bounded search. Browse to its folder.");
                else {snprintf(path,160,"%s",found);config_save(&cfg);message(ICON_INFO,"Aurora candidate found",found);}}
        }else if(which==2 && selected==2){
            char found[160];snprintf(found,sizeof(found),"%s",path);
            if(aurora_browse_path("Select Aurora.xex",found,AURORA_BROWSER_AURORA_XEX)){
                snprintf(path,160,"%s",found);config_save(&cfg);}
        }else if(selected==count-2){
            char edit[160],normalized[160];snprintf(edit,sizeof(edit),"%s",path);
            int rc=aurora_shortcut_edit_path(edit,sizeof(edit),title);
            if(rc>0){if(!aurora_path_normalize(normalized,sizeof(normalized),edit,which==0) ||
                         (which==0 && (!aurora_shortcut_valid_xex(normalized) || !aurora_shortcut_is_current_xex(normalized))) ||
                         (which==1 && !aurora_shortcut_folder_ready(normalized)) ||
                         (which==2 && !aurora_shortcut_valid_aurora(normalized)))
                    message(ICON_ERROR,"Invalid path","Check the drive, folder and XEX. The XEX must match this MoonX360 installation.");
                else {snprintf(path,160,"%s",normalized);config_save(&cfg);}}
        }else{
            struct config defaults;config_defaults(&defaults);
            snprintf(path,160,"%s",which==0?defaults.aurora_main_xex:which==1?defaults.aurora_shortcuts_folder:defaults.aurora_path);
            config_save(&cfg);
        }
    }
}
static void aurora_game_menu(int id,const char *name,const char *chosen_host)
{
    if(!cfg.aurora_enabled){message(ICON_INFO,"Aurora Integration is off","Enable it under Settings > Advanced > Aurora Integration.");return;}
    const char *host=chosen_host?chosen_host:host_saved_identity();
    if(!host[0]){message(ICON_ERROR,"Saved PC required","Connect to a PC with a persistent host ID first.");return;}
    char token[80];int existing=aurora_shortcut_find(host,id);
    snprintf(token,sizeof(token),"%s",existing>=0?aurora_shortcut_at(existing)->link.profile_id:cfg.aurora_default_profile);
    int selected=0;
    for(;;) {
        existing=aurora_shortcut_find(host,id);
        struct moonx_aurora_metadata metadata;memset(&metadata,0,sizeof(metadata));
        if(existing>=0)aurora_shortcut_metadata(existing,&metadata);
        char metadata_id[16];if(metadata.metadata_title_id)snprintf(metadata_id,sizeof(metadata_id),"%08X",metadata.metadata_title_id);
        else snprintf(metadata_id,sizeof(metadata_id),"None");
        struct ui_setting rows[]={
            {"Profile",aurora_profile_label(token),"A selects a factory or saved profile."},
            {existing>=0?"Recreate Shortcut":"Create Shortcut",existing>=0?"Recreate":"Create","Writes the shortcut for this host and App ID."},
            {"Delete Shortcut",existing>=0?"Delete":"Unavailable","Only MoonX360 indexed files may be removed."},
            {"Xbox 360 Metadata",metadata_id,"Optional manual Title ID for metadata only. The shortcut XEX remains 4D583353."},
            {"Refresh Aurora Metadata",existing>=0?"Refresh":"Unavailable","Update display metadata without recreating Direct Launch."},
            {"Aurora Display Title",existing>=0?metadata.display_title:"Unavailable","Edit the Aurora name without changing the launch link."},
            {"Aurora Description",existing>=0?metadata.description:"Unavailable","A real description is preserved by the Aurora sync script."}};
        ui_draw_settings_page("Aurora Shortcut",rows,7,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+6)%7;if(key&DOWN_FLAG)selected=(selected+1)%7;
        if(!(key&A_FLAG))continue;
        if(selected==0){aurora_choose_profile(token);continue;}
        char result[200];
        if(selected==1) {
            if(!aurora_require_main())continue;
            if(existing>=0) {
                if(!aurora_require_main())continue;
                bool ok=aurora_shortcut_recreate(existing,&cfg,token,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,ok?"Shortcut recreated":"Shortcut not recreated",result);
                continue;
            }
            bool ok=aurora_shortcut_create(&cfg,host,id,name,token,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,ok?"Aurora shortcut created":"Shortcut not created",result);
        } else if(selected==2 && existing>=0 && aurora_confirm("Delete this Aurora shortcut?","Other files in its folder are preserved.")) {
            bool ok=aurora_shortcut_delete(existing,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,ok?"Shortcut deleted":"Shortcut not deleted",result);
        } else if(selected==3 && existing>=0) {
            char input[9]="";if(metadata.metadata_title_id)snprintf(input,sizeof(input),"%08X",metadata.metadata_title_id);
            int edited=aurora_shortcut_edit_metadata_id(input);
            if(edited>0) {
                uint32_t title_id=0;bool valid=!input[0] || strlen(input)==8;
                for(int i=0;valid && input[i];i++)if(!isxdigit((unsigned char)input[i]))valid=false;
                if(valid && input[0])title_id=(uint32_t)strtoul(input,NULL,16);
                if(!valid || (input[0] && !title_id))message(ICON_ERROR,"Invalid Title ID","Enter exactly 8 hex digits or leave empty for None.");
                else {bool ok=aurora_shortcut_refresh_metadata(existing,title_id,result,sizeof(result));message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);}
            }
        } else if(selected==4 && existing>=0) {
            bool ok=aurora_shortcut_refresh_metadata(existing,metadata.metadata_title_id,result,sizeof(result));
            message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);
        } else if((selected==5 || selected==6) && existing>=0) {
            char title[128],description[256];snprintf(title,sizeof(title),"%s",metadata.display_title);
            snprintf(description,sizeof(description),"%s",metadata.description);
            char *value=selected==5?title:description;size_t capacity=selected==5?sizeof(title):sizeof(description);
            if(aurora_shortcut_edit_metadata_text(value,capacity,selected==6)>0) {
                bool ok=aurora_shortcut_update_metadata(existing,title,description,metadata.metadata_title_id,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,"Aurora metadata",result);
            }
        }
    }
}
static void aurora_create_all(void)
{
    if(!cfg.aurora_enabled){message(ICON_INFO,"Aurora Integration is off","Enable it first.");return;}
    if(!aurora_require_main())return;
    if(!host_saved_identity()[0]){message(ICON_ERROR,"Saved PC required","Connect to a PC with a persistent host ID first.");return;}
    refresh_server();if(!server_ok || !server.paired){message(ICON_ERROR,"PC unavailable",server_error[0]?server_error:"Pair this PC first.");return;}
    struct artwork_metadata_job job;memset(&job,0,sizeof(job));job.host=server;job.count=-1;
    run_busy("Reading Sunshine apps",NULL,applist_task,&job);
    if(job.count<0 || task_was_cancelled){message(ICON_ERROR,"App list unavailable","Could not read apps from this PC.");return;}
    int made=0,skipped=0;char error[200];const char *host=host_saved_identity();
    for(int i=0;i<job.count;i++) {
        if(aurora_shortcut_find(host,job.apps[i].id)>=0){skipped++;continue;}
        if(aurora_shortcut_create(&cfg,host,job.apps[i].id,job.apps[i].name,cfg.aurora_default_profile,error,sizeof(error)))made++;
        else skipped++;
    }
    char result[200];snprintf(result,sizeof(result),"Created: %d. Skipped: %d. Rescan the Shortcuts folder in Aurora.",made,skipped);
    message(ICON_INFO,"Create All complete",result);
}
static void aurora_manage_shortcuts(void)
{
    int selected=0;
    for(;;) {
        int count=aurora_shortcut_count();
        struct ui_setting rows[AURORA_SHORTCUT_MAX+3];
        int kinds[AURORA_SHORTCUT_MAX+3];
        for(int i=0;i<count;i++) {
            const struct aurora_shortcut_info *r=aurora_shortcut_at(i);
            rows[i].label=r->link.title;rows[i].value=aurora_shortcut_exists(i)?"A Details | X Delete | Y Recreate":"Missing files";
            rows[i].help="Only indexed MoonX360 shortcuts are shown.";
            kinds[i]=UI_OPTION_OPEN;
        }
        rows[count].label="Create All";rows[count].value="Create";rows[count].help="Read the selected host's Sunshine app list.";
        rows[count+1].label="Delete All";rows[count+1].value="Confirm";rows[count+1].help="Remove only indexed MoonX360 shortcut files.";
        rows[count+2].label="Clean Missing Shortcuts";rows[count+2].value="Clean index";rows[count+2].help="Remove entries whose link and XEX are both missing. Aurora database is untouched.";
        kinds[count]=kinds[count+1]=kinds[count+2]=UI_OPTION_ACTION;
        int n=count+3;if(selected>=n)selected=n-1;
        ui_draw_settings_options("Aurora Shortcuts",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(selected<count && (key&(A_FLAG|X_FLAG|Y_FLAG))) {
            const struct aurora_shortcut_info *r=aurora_shortcut_at(selected);
            char name[128],host[80],profile[80],result[200];int app=r->link.app_id;
            snprintf(name,sizeof(name),"%s",r->link.title);snprintf(host,sizeof(host),"%s",r->link.host_id);
            snprintf(profile,sizeof(profile),"%s",r->link.profile_id);
            if(key&A_FLAG){aurora_game_menu(app,name,host);continue;}
            if((key&X_FLAG) && aurora_confirm("Delete this Aurora shortcut?","Only its indexed files will be removed.")) {
                bool ok=aurora_shortcut_delete(selected,result,sizeof(result));message(ok?ICON_CHECK:ICON_ERROR,"Aurora shortcut",result);
            }
            if(key&Y_FLAG) {
                if(!aurora_require_main())continue;
                bool ok=aurora_shortcut_recreate(selected,&cfg,profile,result,sizeof(result));
                message(ok?ICON_CHECK:ICON_ERROR,"Recreate shortcut",result);
            }
            continue;
        }
        if(!(key&A_FLAG))continue;
        if(selected==count)aurora_create_all();
        else if(selected==count+1 && count && aurora_confirm("Delete all MoonX360 Aurora shortcuts?","Only shortcuts created by MoonX360 are removed.")) {
            int removed=0,failed=0;char result[200];
            for(int i=aurora_shortcut_count()-1;i>=0;i--)if(aurora_shortcut_delete(i,result,sizeof(result)))removed++;else failed++;
            snprintf(result,sizeof(result),"Removed: %d. Failed: %d. Aurora may cache removed entries; run Database Cleaner or rescan.",removed,failed);
            message(ICON_INFO,"Delete All complete",result);
        } else if(selected==count+2) {
            int removed=aurora_shortcut_clean_missing();char result[120];
            snprintf(result,sizeof(result),removed<0?"Index is read-only or could not be saved.":"Removed %d missing index entries. Aurora database was not changed.",removed);
            message(removed<0?ICON_ERROR:ICON_INFO,"Clean Missing Shortcuts",result);
        }
    }
}
static void aurora_integration_menu(void)
{
    int selected=0;
    for(;;) {
        char location[160],status[80];
        snprintf(location,sizeof(location),"%s",cfg.aurora_path);
        if(!location[0])snprintf(location,sizeof(location),"Not configured");
        int missing=0;for(int i=0;i<aurora_shortcut_count();i++)if(!aurora_shortcut_exists(i))missing++;
        snprintf(status,sizeof(status),"Generated: %d | Missing: %d",aurora_shortcut_count()-missing,missing);
        const char *main_status=aurora_shortcut_valid_xex(cfg.aurora_main_xex)?"Found":"Missing";
        const char *folder_status=aurora_shortcut_folder_ready(cfg.aurora_shortcuts_folder)?"Ready":"Missing";
        const char *aurora_status=cfg.aurora_path[0] && aurora_shortcut_valid_aurora(cfg.aurora_path)?"Detected candidate":"Not found";
        struct ui_setting rows[]={
            {"Enable Aurora Integration",cfg.aurora_enabled?"On":"Off","Off by default. Enables shortcut creation and direct launch."},
            {"Enable Direct Launch",cfg.aurora_direct_enabled?"On":"Off","On by default when integration is enabled."},
            {"Shortcuts Folder",cfg.aurora_shortcuts_folder,"A browse. Status is shown below."},
            {"MoonX360 XEX Path",cfg.aurora_main_xex,"A browse or auto-detect. Status is shown below."},
            {"Default Shortcut Profile",aurora_profile_label(cfg.aurora_default_profile),"Use game/current, factory or a saved profile."},
            {"Aurora Location",location,"Common locations are detected; edit if installed elsewhere."},
            {"Shortcut Status",status,"Only MoonX360 files are counted; Aurora cache state cannot be verified."},
            {"Manage Shortcuts","Open","A details, X delete, Y recreate."},
            {"Create All Shortcuts","Create","Read apps for the selected PC."},
            {"Clean Missing Shortcuts","Clean index","Never edits Aurora's database."},
            {"Aurora Cache Handling",cfg.aurora_cache_handling?"Manual":"Safe","Both modes leave Aurora's database intact; use its cleaner or rescan."},
            {"MoonX360 XEX Status",main_status,"Found means the file opens with an XEX2 header. Shortcut creation also verifies this installation."},
            {"Shortcuts Folder Status",folder_status,"Missing folders can be created through Browse > Create Folder."},
            {"Aurora Path Status",aurora_status,"A readable Aurora.xex with XEX2 header is required for detection; Direct Launch is independent."},
            {"Refresh All Aurora Metadata","Refresh","Rebuild display metadata sidecars without changing any shortcut XEX or launch link."},
            {"Install Aurora Metadata Sync","Install","Copy the MoonX360 utility to the configured Aurora installation. Run it from Aurora Scripts."}};
        const int n=(int)(sizeof(rows)/sizeof(rows[0]));
        const int kinds[]={UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_OPEN,UI_OPTION_OPEN,UI_OPTION_OPEN,
                           UI_OPTION_OPEN,UI_OPTION_INFO,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_CYCLE,
                           UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_ACTION,UI_OPTION_ACTION};
        ui_draw_settings_options("Aurora Integration",rows,kinds,n,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&UP_FLAG)selected=(selected+n-1)%n;if(key&DOWN_FLAG)selected=(selected+1)%n;
        if(!(key&(A_FLAG|LEFT_FLAG|RIGHT_FLAG)))continue;
        if(selected==0){cfg.aurora_enabled=!cfg.aurora_enabled;if(cfg.aurora_enabled)aurora_detect_main(true);}
        else if(selected==1)cfg.aurora_direct_enabled=!cfg.aurora_direct_enabled;
        else if(selected==2 || selected==3 || selected==5)aurora_path_menu(selected==3?0:selected==2?1:2);
        else if(selected==4)aurora_choose_profile(cfg.aurora_default_profile);
        else if(selected==7)aurora_manage_shortcuts();
        else if(selected==8)aurora_create_all();
        else if(selected==9){int removed=aurora_shortcut_clean_missing();char text[100];snprintf(text,sizeof(text),"Removed %d missing index entries.",removed);message(removed<0?ICON_ERROR:ICON_INFO,"Clean Missing Shortcuts",text);}
        else if(selected==10)cfg.aurora_cache_handling=!cfg.aurora_cache_handling;
        else if(selected==14){int done=0,failed=0;char detail[160];
            for(int i=0;i<aurora_shortcut_count();i++){
                struct moonx_aurora_metadata metadata;aurora_shortcut_metadata(i,&metadata);
                if(aurora_shortcut_refresh_metadata(i,metadata.metadata_title_id,detail,sizeof(detail)))done++;else failed++;
            }
            snprintf(detail,sizeof(detail),"Updated: %d. Failed: %d. Run MoonX360Sync in Aurora.",done,failed);
            message(failed?ICON_ERROR:ICON_CHECK,"Aurora metadata",detail);}
        else if(selected==15){char detail[160];
            bool installed=aurora_shortcut_install_sync(cfg.aurora_path,detail,sizeof(detail));
            message(installed?ICON_CHECK:ICON_ERROR,"Aurora metadata sync",detail);}
        if((selected<=5 || selected==10) && !config_save(&cfg))message(ICON_ERROR,"Aurora settings not saved","Check MoonX360 storage permissions.");
    }
}
#endif
#ifdef _XBOX
static void art_launch_begin(int id)
{
    art_pause(false);art_loader_start();art_drain();
    if(plat_atomic_load(&art_request)>=0 && art_job.protocol_app!=id)plat_atomic_store(&art_io_cancel,1);
    art_key(&opening_art_key,id);opening_art_id=id;opening_art_pin=true;
    int slot=ui_cover_find(&art_cache,&opening_art_key);if(slot>=0)art_cache.items[slot].pinned=true;
    art_request_app(id,true,true);
}
static void art_launch_tick(void)
{
    art_drain();
    int slot=ui_cover_find(&art_cache,&opening_art_key);
    if(slot>=0 && art_cache.items[slot].pixels) {
        const struct ui_cover_entry *e=art_cache.items+slot;
        launch_offer_art(e->pixels,e->key.w,e->key.h,e->generation);
    }
    if(!plat_atomic_load(&art_streaming))art_request_app(opening_art_id,true,true);
}
static void launch_drop_art(void)
{
    /* The stable RAM cache stays bounded to twelve entries. The dedicated GPU
     * launch textures own all presentation resources across this handoff. */
    ui_drop_main_cache();art_memory();
}
#endif
static void clear_apps(void)
{
    ui_drop_main_cache();art_context++;app_count=0;app_cache.valid=false;
    gs_server_free(&server);memset(&server,0,sizeof(server));server_ok=false;
    memset(app_art,0,sizeof(app_art));memset(art_generation,0,sizeof(art_generation));art_version++;art_memory();
}

static void stop_art_loader(plat_thread **loader)
{
    if(*loader){plat_atomic_store(&art_streaming,1);plat_atomic_store(&art_io_cancel,1);plat_atomic_store(&art_cancel,1);plat_thread_join(*loader);*loader=NULL;}
    if(art_job.slot>=0 && art_job.slot<UI_COVER_LIMIT)art_cache.items[art_job.slot].inflight=false;
    free(art_result);art_result=NULL;plat_atomic_store(&art_request,-1);plat_atomic_store(&art_ready,-1);
    plat_atomic_store(&art_finished,0);plat_atomic_store(&art_persist,0);art_persist_pixels=NULL;
}
static void launch_defaults_menu(void)
{
    struct config next=cfg;int sel=0;
    for(;;) {
        char value[32];snprintf(value,sizeof(value),"%d s",next.launch_cover_ms/1000);
        struct ui_setting rows[]={{"Launch coverage",value,"Cover time after first decoded frame. This timer does not detect game readiness."},
            {"Launch animation",next.launch_animation?"On":"Off","Animate application launch independently of focus animation."},
            {"Save","Save","Save global launch preferences."}};
        ui_draw_settings_page("Launch coverage",rows,3,sel);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)sel=(sel+2)%3;if(key&DOWN_FLAG)sel=(sel+1)%3;
        if(key&(LEFT_FLAG|RIGHT_FLAG|A_FLAG)) {
            if(!sel)next.launch_cover_ms=((next.launch_cover_ms/1000+((key&LEFT_FLAG)?10:1))%11)*1000;
            else if(sel==1)next.launch_animation=!next.launch_animation;
            else if(key&A_FLAG) {
                errno=0;if(config_save(&next)){cfg=next;return;}int error=errno;
                char line[160];snprintf(line,sizeof(line),"[STORAGE] global Launch Coverage config_save failed errno=%d\n",error);plat_log(line);plat_diagnostics_flush();
                message(ICON_ERROR,"Settings not saved",error==ENOSPC?"The storage device reported insufficient space. Previous settings were preserved.":"Could not save moonlight.ini. See storage diagnostics for the failing operation.");
            }
        }
    }
}


/* ------------------------------------------------------------ main menu */

static void *quit_task(void *arg)
{
    bool *ok=(bool*)arg;unsigned operation=task_generation;
    /* A host control request owns its token; never borrow video/old discovery state. */
    struct gs_server control=server;control.cancel=&task_cancel;control.wake_cancel=NULL;
    control.rtsp_session_url=NULL;control.info.rtspSessionUrl=NULL;control.info_timeout_ms=0;
    control.info.address=control.address;control.info.serverInfoAppVersion=control.app_version;
    control.info.serverInfoGfeVersion=control.gfe_version;
    cl_log("[STOP] session=%u operation=%u host=%s app=%d cancel=%d state=request\n",session_generation,operation,control.uuid,control.current_game,plat_atomic_load(&task_cancel));
    *ok=gs_quit(&control);
    if(operation!=task_generation || strcmp(control.uuid,server.uuid) || strcmp(control.address,server.address))*ok=false;
    if(*ok)server.current_game=control.current_game;
    cl_log("[STOP] session=%u operation=%u host=%s app=%d cancel=%d state=response ok=%d protocol=%d error=%s\n",session_generation,operation,control.uuid,control.current_game,plat_atomic_load(&task_cancel),*ok,gs_error_kind(),*ok?"none":gs_error());
    gs_server_free(&control);return NULL;
}

static void *unpair_task(void *arg)
{
    bool *ok = (bool *)arg;
    *ok = gs_unpair(&server);
    return NULL;
}


static void ui_memory_menu(void)
{
    struct ui_memory_info info;ui_draw_memory(&info);struct ui_stat rows[8];
    rows[0].label="GPU UI textures (pixel payload)";snprintf(rows[0].value,64,"%u KiB",info.gpu_bytes/1024);
    rows[1].label="GPU glyph atlas";snprintf(rows[1].value,64,"%u KiB",info.glyph_bytes/1024);
    rows[2].label="Image cache CPU / GPU";snprintf(rows[2].value,64,"%u / %u KiB",info.cover_cpu_bytes/1024,info.cover_gpu_bytes/1024);
    rows[3].label="Loaded covers CPU / GPU";snprintf(rows[3].value,64,"%u / %u",info.loaded_covers,info.gpu_covers);
    rows[4].label="Button atlas CPU / GPU";snprintf(rows[4].value,64,"%u / %u bytes",info.button_cpu_bytes,info.button_gpu_bytes);
    rows[5].label="Commands / fixed command storage";snprintf(rows[5].value,64,"%u / %u KiB",info.commands,info.command_bytes/1024);
    rows[6].label="Software frame fallbacks";snprintf(rows[6].value,64,"%u",info.software_fallbacks);
    rows[7].label="Home wallpaper CPU (fixed)";snprintf(rows[7].value,64,"6075 KiB");
    ui_draw_stats(ui_translate("UI resources"),rows,8,"Logical texture payload excludes XDK allocation padding. Menu textures are released before video starts.");ui_present();wait_button();
}

static void network_diagnostics_menu(void)
{
    struct performance_sample sample;video_get_session_performance(&sample);
    struct ui_stat rows[8];
    rows[0].label="Incoming H.264 payload (last session)";
    if(sample.tail_valid)snprintf(rows[0].value,64,"%.2f Mbps",sample.payload_mbps);
    else snprintf(rows[0].value,64,"Unavailable (enable Detailed overlay)");
    rows[1].label="Packet loss";snprintf(rows[1].value,64,"Unavailable");
    rows[2].label="FEC recovered packets";snprintf(rows[2].value,64,"%u",sample.fec_recovered);
    rows[3].label="FEC failed data deficit";snprintf(rows[3].value,64,"%u",sample.fec_failed);
    rows[4].label="Queue age / peak (last session)";
    if(sample.frames)snprintf(rows[4].value,64,"%.2f / %.2f ms",sample.queue_us/1000.0,sample.queue_peak_us/1000.0);
    else snprintf(rows[4].value,64,"Unavailable");
    rows[5].label="Frames dropped";
    if(sample.frames)snprintf(rows[5].value,64,"%u",sample.drops);else snprintf(rows[5].value,64,"Unavailable");
    rows[6].label="Network RTT";
    if(sample.rtt_valid)snprintf(rows[6].value,64,"%u ms",sample.rtt_ms);else snprintf(rows[6].value,64,"Unavailable");
    rows[7].label="Network jitter";snprintf(rows[7].value,64,"Unavailable");
    ui_draw_stats(ui_translate("Network diagnostics"),rows,8,"Last stopped session. H.264 payload excludes network overhead. Frame gaps are not packet loss.");
    ui_present();int key=wait_button();tab_key(key,UI_SETTINGS);
}

static void latency_timing_row(struct ui_stat *row,const char *label,int metric)
{
    struct perf_summary p;perf_get_summary(metric,&p);
    row->label=label;
    if(!p.count)snprintf(row->value,64,"Unavailable");
    else snprintf(row->value,64,"p50 %.2f | p95 %.2f | p99 %.2f ms",
        p.p50/1000.0,p.p95/1000.0,p.p99/1000.0);
}
static void latency_count_row(struct ui_stat *row,const char *label,int metric,const char *unit)
{
    struct perf_summary p;perf_get_summary(metric,&p);
    row->label=label;
    if(!p.count)snprintf(row->value,64,"Unavailable");
    else snprintf(row->value,64,"now %u | p95 %u | max %u %s",p.current,p.p95,p.max,unit);
}
static void latency_diagnostics_menu(void)
{
    struct performance_sample s;video_get_session_performance(&s);
    int page=0;
    for(;;){
        struct ui_stat rows[10];int n=0;char note[192];
        if(page==0){
            latency_timing_row(&rows[n++],"Input poll interval",PERF_INPUT_INTERVAL);
            latency_timing_row(&rows[n++],"Poll and state work",PERF_INPUT_WORK);
            latency_timing_row(&rows[n++],"Sample to Moonlight enqueue",PERF_CONTROLLER_SAMPLE_ENQUEUE);
            latency_timing_row(&rows[n++],"Moonlight queue to send",PERF_CONTROLLER_QUEUE_SEND);
            latency_timing_row(&rows[n++],"Controller local latency",PERF_CONTROLLER_LOCAL);
            latency_count_row(&rows[n++],"Input queue depth (sampled)",PERF_INPUT_QUEUE_DEPTH,"packets");
            latency_timing_row(&rows[n++],"Holder age at dequeue",PERF_INPUT_QUEUE_AGE);
            latency_timing_row(&rows[n++],"Oldest queued holder age",PERF_INPUT_OLDEST_AGE);
            latency_timing_row(&rows[n++],"Input send work",PERF_INPUT_SEND_WORK);
            snprintf(note,sizeof(note),"1/5. Last session. Controller local latency ends at network handoff; it is not input-to-photon. LB/RB: page. B: back.");
        }else if(page==1){
            rows[n].label="UDP packets / bytes";
            if(s.video_packets || perf_capture_duration_us())snprintf(rows[n++].value,64,"%u / %u",s.video_packets,s.video_bytes);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="RTP/FEC completed frames";
            if(s.complete_frames || perf_capture_duration_us())snprintf(rows[n++].value,64,"%u",s.complete_frames);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="RTP data / FEC accepted";snprintf(rows[n++].value,64,"%u / %u",s.accepted_data_packets,s.accepted_fec_packets);
            latency_timing_row(&rows[n++],"Observed RTP gap wait",PERF_VIDEO_RTP_WAIT);
            latency_timing_row(&rows[n++],"First packet to FEC block",PERF_VIDEO_RTP_FRAME_SPAN);
            rows[n].label="FEC recovered / failed deficit";snprintf(rows[n++].value,64,"%u / %u",s.fec_recovered,s.fec_failed);
            rows[n].label="OOS / late / invalid packets";snprintf(rows[n++].value,64,"%u / %u / %u",s.oos,s.late_packets,s.invalid_packets);
            latency_timing_row(&rows[n++],"Host-reported processing",PERF_HOST_PROCESSING);
            rows[n].label="RTT / exact packet loss";if(s.rtt_valid)snprintf(rows[n++].value,64,"%u ms / unavailable",s.rtt_ms);else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="Last video packet age";if(s.last_video_packet_age_ms!=UINT32_MAX)snprintf(rows[n++].value,64,"%u ms at stop",s.last_video_packet_age_ms);else snprintf(rows[n++].value,64,"Unavailable");
            snprintf(note,sizeof(note),"2/5. RTP wait starts only after an observed sequence gap. No fixed 10 ms queue delay is active in this checkout. LB/RB: page.");
        }else if(page==2){
            double complete=s.complete_frame_fps,callback=s.callback_fps,decoded=s.decoded_fps,presented=s.presented_fps;
#ifdef _XBOX
            if(perf_capture_duration_us()){complete=last_capture_rates[0];callback=last_capture_rates[1];decoded=last_capture_rates[2];presented=last_capture_rates[3];}
#endif
            rows[n].label="Requested / negotiated FPS";snprintf(rows[n++].value,64,"%d / unavailable",s.requested_fps);
            rows[n].label="RTP complete FPS";
            if(s.complete_frames || perf_capture_duration_us())snprintf(rows[n++].value,64,"%.2f",complete);
            else snprintf(rows[n++].value,64,"Unavailable");
            rows[n].label="Decoder callback FPS";snprintf(rows[n++].value,64,"%.2f",callback);
            rows[n].label="Successfully decoded FPS";snprintf(rows[n++].value,64,"%.2f",decoded);
            rows[n].label="Presented calls FPS";snprintf(rows[n++].value,64,"%.2f",presented);
            latency_count_row(&rows[n++],"Decode queue depth",PERF_VIDEO_DU_DEPTH,"units");
            latency_timing_row(&rows[n++],"Decode queue age",PERF_VIDEO_DU_AGE);
            struct perf_summary q;perf_get_summary(PERF_VIDEO_DU_AGE,&q);
            rows[n].label="Queue p95 in frame budgets";if(q.count && s.requested_fps>0)snprintf(rows[n++].value,64,"%.2f @ %d FPS",q.p95*s.requested_fps/1000000.0,s.requested_fps);else snprintf(rows[n++].value,64,"Unavailable");
            latency_timing_row(&rows[n++],"H.264 avcodec call",PERF_H264_DECODE);
            rows[n].label="Last decode / Present age";
            if(s.last_decoded_age_ms!=UINT32_MAX && s.last_presented_age_ms!=UINT32_MAX)
                snprintf(rows[n++].value,64,"%u / %u ms",s.last_decoded_age_ms,s.last_presented_age_ms);
            else snprintf(rows[n++].value,64,"Unavailable");
            snprintf(note,sizeof(note),"3/5. Each FPS stage is counted independently. Present calls do not prove scanout. LB/RB: page.");
        }else if(page==3){
            latency_timing_row(&rows[n++],"Y / texture transfer",PERF_Y_TRANSFER);
            latency_timing_row(&rows[n++],"U / texture transfer",PERF_U_TRANSFER);
            latency_timing_row(&rows[n++],"V / texture transfer",PERF_V_TRANSFER);
            latency_timing_row(&rows[n++],"Total YUV transfer",PERF_YUV_TRANSFER);
            latency_count_row(&rows[n++],"Cached texture slots free",PERF_CACHED_FREE_SLOTS,"slots");
            latency_timing_row(&rows[n++],"CPU GPU submit",PERF_CPU_SUBMIT);
            latency_timing_row(&rows[n++],"Ready to Present call",PERF_FRAME_READY_PRESENT);
            latency_timing_row(&rows[n++],"Present call CPU",PERF_PRESENT_CALL);
            latency_count_row(&rows[n++],"Audio queued",PERF_AUDIO_QUEUED_MS,"ms est.");
            latency_timing_row(&rows[n++],"Opus decode",PERF_AUDIO_DECODE);
            snprintf(note,sizeof(note),"4/5. CPU Present and fence age do not prove scanout. Audio queue ms is estimated. LB/RB: page. B: back.");
        }else{
            const struct video_progress_snapshot *p=&last_video_progress;
            rows[n].label="Last video stall";snprintf(rows[n++].value,64,"%s",video_stall_name(last_video_watchdog.last_kind));
            rows[n].label="Stall mask / max duration";snprintf(rows[n++].value,64,"%u / %u ms",last_video_watchdog.classifications,last_video_watchdog.maximum_stall_ms);
            rows[n].label="RX / assembled / FFmpeg submit";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_RX],p->count[VP_ASSEMBLED],p->count[VP_SUBMITTED]);
            rows[n].label="Decoded / queued / selected";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_DECODED],p->count[VP_QUEUED],p->count[VP_SELECTED]);
            rows[n].label="Uploaded / GPU submit / fence done";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_UPLOADED],p->count[VP_GPU_SUBMITTED],p->count[VP_FENCE_COMPLETED]);
            rows[n].label="Present called / returned / serial";snprintf(rows[n++].value,64,"%u / %u / %u",p->count[VP_PRESENT_CALLED],p->count[VP_PRESENT_COMPLETED],p->frame_serial);
            rows[n].label="Render iterations / queue age";snprintf(rows[n++].value,64,"%u / %u ms",p->count[VP_RENDER_ITERATION],p->max_queue_age_ms);
            rows[n].label="Maximum pending fence age";snprintf(rows[n++].value,64,"%u ms",p->max_gpu_wait_ms);
            rows[n].label="Recovery attempts L1-L6";snprintf(rows[n++].value,64,"%u,%u,%u,%u,%u,%u",last_video_watchdog.attempts[1],last_video_watchdog.attempts[2],last_video_watchdog.attempts[3],last_video_watchdog.attempts[4],last_video_watchdog.attempts[5],last_video_watchdog.attempts[6]);
            rows[n].label="Recovered / failed | IDR / reset";snprintf(rows[n++].value,64,"%u / %u | %u / %u",last_video_watchdog.successes,last_video_watchdog.failures,p->count[VP_IDR_REQUESTED],p->count[VP_DECODER_RESET]);
            snprintf(note,sizeof(note),"5/5. Last stopped session. See last-video-stall.txt for the event summary. Present return is CPU-side only. LB/RB: page.");
        }
        ui_draw_stats("Latency diagnostics",rows,n,note);ui_present();
        int key=wait_button();if(key&B_FLAG)return;
        if(key&(RB_FLAG|RIGHT_FLAG|A_FLAG))page=(page+1)%5;
        else if(key&(LB_FLAG|LEFT_FLAG))page=(page+4)%5;
    }
}

/* Wake operations use a private server object and never execute on the UI owner. */
struct wake_job {
    struct cached_host host;
    volatile int cancel,done,phase;
    bool replied;
};
static void *wake_task(void *arg)
{
    struct wake_job *j=(struct wake_job*)arg;
    if(!wake_send(j->host.mac)){plat_atomic_store(&j->phase,-1);plat_atomic_store(&j->done,1);return NULL;}
    plat_atomic_store(&j->phase,1);
    uint32_t start=plat_now_ms();
    while(!plat_atomic_load(&j->cancel) && plat_now_ms()-start<30000) {
        struct gs_server reply;memset(&reply,0,sizeof(reply));
        int remaining=30000-(int)(plat_now_ms()-start);
        if(remaining<=0)break;
        j->replied=gs_wake_probe(&reply,j->host.ip,j->host.port,remaining<1200?remaining:1200,&j->cancel);
        /* A response from a different UUID at a reused address is not this PC. */
        if(j->replied && !wake_identity(j->host.uuid,reply.uuid))j->replied=false;
        gs_server_free(&reply);
        if(j->replied)break;
        for(int i=0;i<10 && !plat_atomic_load(&j->cancel) && plat_now_ms()-start<30000;i++)plat_sleep_ms(50);
    }
    plat_atomic_store(&j->done,1);return NULL;
}
static bool wake_host(void)
{
    int index=selected_host_index();
    if(index<0)return false;
    struct wake_job job;memset(&job,0,sizeof(job));job.host=hosts.hosts[index];
    unsigned char mac[6];
    if(!wake_mac(job.host.mac,mac)){message(ICON_INFO,"Wake PC","Set a valid host MAC first.");return false;}
    plat_thread *thread=plat_thread_start(wake_task,&job);
    if(!thread){message(ICON_ERROR,"Wake PC","Could not start the wake worker.");return false;}
    while(!plat_atomic_load(&job.done)) {
        if(input_menu_pressed()&B_FLAG)plat_atomic_store(&job.cancel,1);
        const char *status=plat_atomic_load(&job.cancel)?"Cancelling...":plat_atomic_load(&job.phase)==1?
            "Packet sent. Waiting up to 30 seconds for the server. B cancels.":"Sending wake packet...";
        ui_draw_busy("Wake PC",status,plat_now_ms());ui_present();plat_sleep_ms(16);
    }
    plat_thread_join(thread);
    if(plat_atomic_load(&job.cancel))return false;
    if(job.replied) {
        hosts.hosts[index].online=true;next_discovery=0;
        message(ICON_INFO,"PC responded","The selected GameStream server is available.");return true;
    }
    else message(ICON_INFO,"Wake PC",plat_atomic_load(&job.phase)<0?"Could not send the wake packet.":
        "Packet sent, but the PC did not respond. Check PC Wake-on-LAN support, power and network settings.");
    return false;
}
static void edit_host_mac(void)
{
    int index=selected_host_index();
    if(index<0)return;
    unsigned char bytes[6]={0};wake_mac(hosts.hosts[index].mac,bytes);int cursor=0;
    for(;;) {
        char text[64],mac[18];snprintf(mac,sizeof(mac),"%02X:%02X:%02X:%02X:%02X:%02X",bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5]);
        snprintf(text,sizeof(text),"%s  [%d/12]",mac,cursor+1);
        struct ui_setting rows[]={{"Host MAC",text,"Left/Right: digit. Up/Down: hex value. A saves; B cancels."},
            {"Wake-on-LAN","PC setup","Requires PC firmware, network adapter and power settings that support Wake-on-LAN."}};
        ui_draw_settings_page("Host MAC",rows,2,0);ui_present();int key=wait_button();
        if(key&B_FLAG)return;
        if(key&LEFT_FLAG)cursor=(cursor+11)%12;if(key&RIGHT_FLAG)cursor=(cursor+1)%12;
        if(key&(UP_FLAG|DOWN_FLAG)) {
            int shift=(cursor&1)?0:4, digit=(bytes[cursor/2]>>shift)&15;
            digit=(digit+((key&UP_FLAG)?1:15))&15;
            bytes[cursor/2]=(unsigned char)((bytes[cursor/2]&~(15<<shift))|(digit<<shift));
        }
        if(key&A_FLAG) {
            unsigned char valid[6];if(!wake_mac(mac,valid)){message(ICON_ERROR,"Host MAC","Enter a nonzero unicast MAC address.");continue;}
            strcpy(hosts.hosts[index].mac,mac);hosts.hosts[index].mac_manual=true;save_hosts();
            if(host_cache_save_failed)message(ICON_ERROR,"Host MAC","MAC kept for this run. Could not save hosts.tsv.");
            return;
        }
    }
}
static void connection_diagnosis_menu(void)
{
    struct ui_setting rows[]={{"Host",cfg.host,"Selected network address."},
        {"Availability",server_ok?"Online":"Offline",feature_diagnosis(server_error[0]?server_error:gs_error(),server_ok,server_ok && server.paired)},
        {"Pairing",server_ok && server.paired?"Paired":"Pairing required","This diagnosis does not change host configuration or permissions."}};
    ui_draw_settings_page("Connection diagnosis",rows,3,1);ui_present();while(!(wait_button()&(A_FLAG|B_FLAG))){}
}
static void manage_host(void)
{
    int index=selected_host_index();
    if(index<0)return;int selected=0;
    for(;;) {
        struct cached_host *h=hosts.hosts+index;
        struct ui_setting rows[]={
            {"Host nickname",h->alias[0]?h->alias:h->name,"A local display name. The server identity and pairing stay unchanged."},
            {"Default host",h->is_default?"On":"Off","Select this PC at application startup."},
            {"Wake when connecting",h->auto_wake?"On":"Off","Optional. An offline host is sent a wake packet before connecting. B cancels."},
            {"Host UUID",h->uuid[0]?h->uuid:"Unavailable","Stable identity received from this host."},
            {"IP address",h->ip,"Address used by discovery and connection."},
            {"Host MAC",h->mac[0]?h->mac:"Edit","Set the MAC for the network adapter that supports Wake-on-LAN."},
            {"Wake PC","Send packet","Packet sent and PC responded are different results."},
            {"Remove saved host","Confirm...","Removes this cache entry. Certificates are preserved; discovery may find the PC again."},
            {"Connection diagnosis","Open","Review availability, pairing and recommended checks."}};
        int kinds[]={UI_OPTION_ACTION,UI_OPTION_TOGGLE,UI_OPTION_TOGGLE,UI_OPTION_INFO,UI_OPTION_INFO,UI_OPTION_OPEN,UI_OPTION_ACTION,UI_OPTION_ACTION,UI_OPTION_OPEN};
        ui_draw_settings_options("Host settings",rows,kinds,9,selected);ui_present();int key=wait_button();
        if(key&B_FLAG)return;if(key&UP_FLAG)selected=(selected+8)%9;if(key&DOWN_FLAG)selected=(selected+1)%9;
        if(!(key&A_FLAG))continue;
        if(selected==0){char name[64];snprintf(name,sizeof(name),"%s",h->alias[0]?h->alias:h->name[0]?h->name:"PC");if(edit_profile_name(name))strcpy(h->alias,name);}
        if(selected==1){bool next=!h->is_default;for(int i=0;i<hosts.count;i++)hosts.hosts[i].is_default=false;h->is_default=next;}
        if(selected==2)h->auto_wake=!h->auto_wake;
        if(selected==5)edit_host_mac();if(selected==6)wake_host();if(selected==8)connection_diagnosis_menu();
        if(selected==7) {
            int confirm=0;struct ui_setting options[]={{"Cancel","Back",NULL},{"Remove saved host",h->alias[0]?h->alias:h->ip,"Only this saved host entry is removed."}};
            for(;;){ui_draw_settings_page("Remove saved host?",options,2,confirm);ui_present();key=wait_button();if(key&B_FLAG){confirm=0;break;}if(key&(UP_FLAG|DOWN_FLAG))confirm=!confirm;if(key&A_FLAG)break;}
            if(confirm){memmove(h,h+1,(hosts.count-index-1)*sizeof(*h));hosts.count--;cfg.host[0]=0;cfg.host_uuid[0]=0;server_ok=false;clear_apps();save_hosts();bool saved=config_save(&cfg);if(host_cache_save_failed || !saved)message(ICON_ERROR,"Host settings","Host removed for this run. Could not persist the removal.");return;}
        }
        if(selected<=2){save_hosts();if(host_cache_save_failed)message(ICON_ERROR,"Host settings","Could not save hosts.tsv. Previous file is recoverable from backup.");}
    }
}
static void host_options_menu(void)
{
    int location=ui_location_enter("Host actions");
    int sel=0;
    for(;;) {
        struct ui_setting rows[8]={
            {"Refresh host","Check",cfg.host},
            {"Pair with host",server_ok && server.paired?"Paired":"Pairing required","Enter the PIN in Vibepollo or Sunshine."},
            {"Stop app",server.current_game?"Stop on PC":"Not running","Stops the app on the selected PC."},
            {"Unpair","Remove pairing","Forget this console on this host."},
            {"Wake PC","Send packet","Requires PC firmware, network adapter and power settings that support Wake-on-LAN."},
            {"Host MAC","Edit","Set a valid host MAC first."},
            {"Host settings","Open","Nickname, default host, automatic wake and removal."},
            {"Connection diagnosis","Open","Review availability, pairing and recommended checks."}
        };
        ui_draw_settings_page("Host actions",rows,8,sel);ui_present();int key=wait_button();
        if((key&B_FLAG) || tab_key(key,UI_SETTINGS)){ui_location_restore(location);return;}
        if(key&UP_FLAG)sel=(sel+7)%8;if(key&DOWN_FLAG)sel=(sel+1)%8;
        if(!(key&(A_FLAG|PLAY_FLAG)))continue;
        if(!cfg.host[0]) {message(ICON_INFO,"Choose a host","Press Y on Home to choose or add a host.");continue;}
        if(sel==0)refresh_server();
        else if(sel==1) {if(server_ok && !server.paired){do_pair();if(task_was_cancelled)continue;}refresh_server();}
        else if(sel==4)wake_host();
        else if(sel==5)edit_host_mac();
        else if(sel==6)manage_host();
        else if(sel==7)connection_diagnosis_menu();
        else {
            bool ok=false;
            if(server_ok && server.paired)refresh_server();
            if(!server_ok || !server.paired) {message(ICON_INFO,"Host unavailable","Connect and pair with this host first.");continue;}
            run_busy(sel==2?"Quitting app":"Unpairing",NULL,sel==2?quit_task:unpair_task,&ok);
            if(!ok)message(ICON_ERROR,"Host request failed",gs_error());
            refresh_server();
        }
    }
}
/* Details/context stays explicit; A on Home never opens it as an intermediate step. */
static bool host_details(void)
{
    int sel=0,location=ui_location_enter("Host details");
    for(;;) {
        int index=selected_host_index();const struct cached_host *saved=index>=0?hosts.hosts+index:NULL;
        bool current=server_ok && (!cfg.host_uuid[0] || wake_identity(cfg.host_uuid,server.uuid));
        char last_seen[48]="Unavailable";if(saved && saved->last_seen) {
            time_t t=saved->last_seen;struct tm *utc=gmtime(&t);if(utc)strftime(last_seen,sizeof(last_seen),"%Y-%m-%d %H:%M UTC",utc);
        }
        char permissions[96];
        if(current && server.metadata.caps.permissions)snprintf(permissions,sizeof(permissions),"%s / %s / %s",
            server.metadata.caps.app_list?"List Apps":"No List Apps",server.metadata.caps.app_launch?"Launch Apps":"No Launch Apps",
            server.metadata.caps.permission_mask&GS_PERM_CONTROLLER?"Controller":"No Controller");
        else snprintf(permissions,sizeof(permissions),"Not advertised");
        char limiter[96]="Not advertised";
        if(current && server.metadata.caps.frame_limiter) {
            const struct gs_capabilities *c=&server.metadata.caps;
            if(!c->frame_limiter_enabled)snprintf(limiter,sizeof(limiter),"Off");
            else if(c->frame_limit_millihz)snprintf(limiter,sizeof(limiter),"%.2f FPS cap (%d Hz class)",c->frame_limit_millihz/1000.0,gs_refresh_class(c->frame_limit_millihz/1000.0));
            else snprintf(limiter,sizeof(limiter),"Enabled / Automatic");
        }
        const char *software=current?gs_host_type_name(server.metadata.type):"Unavailable";
        if(current && server.metadata.type==GS_HOST_UNKNOWN && server.metadata.caps.permissions)software="Apollo-compatible host";
        struct ui_setting rows[]={
            {"Play / Connect",current?(server.paired?"Ready":"Pair first"):"Check host","Connect using the saved server identity."},
            {"Name",host_display_name(),NULL},
            {"Software",software,"Capability fields, rather than branding, select optional extensions."},
            {"Version",current && server.metadata.software_version[0]?server.metadata.software_version:"Not advertised","The protocol version is separate from the host software release."},
            {"Status",current?"Online":"Offline",NULL},
            {"Pairing",current?(server.paired?"Paired":"Pairing required"):saved && saved->pairing_saved?"Previously paired":"Unknown","Offline status does not remove this console's credentials."},
            {"Last known IP",cfg.host,"Advanced network endpoint. Automatic rediscovery is the normal path."},
            {"Last seen",last_seen,NULL},
            {"Server identity",cfg.host_uuid[0]?cfg.host_uuid:"Legacy / unavailable",NULL},
            {"Protocol",current?server.app_version:"Unavailable",NULL},
            {"Client permissions",permissions,"Enable Launch Apps or Controller Input for this client on the PC when denied."},
            {"Virtual display",current && server.metadata.caps.virtual_display?(server.metadata.caps.virtual_display_ready?"Ready":"Driver not ready"):"Not advertised","Uses the requested stream size/FPS. Host display configuration stays on the PC."},
            {"Host frame limiter",limiter,"Advertised host configuration; this is not a measured or negotiated stream rate."},
            {"Discovery",cfg.mdns_discovery?"Automatic":"Off",NULL},
            {"Connection test","Run","Bounded endpoint validation and same-identity LAN recovery."},
            {"Host actions","Open","Wake, rename, pair, forget or change advanced host settings."}};
        int kinds[16];for(int i=0;i<16;i++)kinds[i]=UI_OPTION_INFO;kinds[0]=kinds[14]=UI_OPTION_ACTION;kinds[15]=UI_OPTION_OPEN;
        ui_draw_settings_options("Host details",rows,kinds,16,sel);ui_present();
        int key=wait_button();if((key&B_FLAG)||tab_key(key,UI_HOME)){ui_location_restore(location);return false;}
        if(key&UP_FLAG)sel=(sel+15)%16;if(key&DOWN_FLAG)sel=(sel+1)%16;
        if(key&A_FLAG) {if(sel==0){ui_location_restore(location);return true;}if(sel==14)refresh_server();if(sel==15)host_options_menu();}
    }
}
static bool forget_selected_host(void)
{
    int index=selected_host_index();if(index<0)return false;
    int choice=0;struct ui_setting rows[]={{"Cancel","Back",NULL},{"Forget host",host_display_name(),"Removes the saved host. Client credentials and other paired PCs are preserved."}};
    for(;;){ui_draw_settings_page("Forget host?",rows,2,choice);ui_present();int key=wait_button();
        if(key&B_FLAG)return false;if(key&(UP_FLAG|DOWN_FLAG))choice=!choice;
        if(key&A_FLAG){if(!choice)return false;break;}}
    memmove(hosts.hosts+index,hosts.hosts+index+1,(hosts.count-index-1)*sizeof(hosts.hosts[0]));hosts.count--;
    cfg.host[0]=cfg.host_uuid[0]=0;server_ok=false;gs_server_free(&server);memset(&server,0,sizeof(server));clear_apps();
    save_hosts();bool saved=config_save(&cfg);
    if(!saved || host_cache_save_failed)message(ICON_ERROR,"Host removed for this session","Could not persist the removal. Check storage.");
    return true;
}
static bool recover_host_ui(void)
{
    while(!server_ok && !task_was_cancelled && cfg.host[0]) {
        char title[128];snprintf(title,sizeof(title),ui_translate("%s unavailable"),host_display_name());
        ui_draw_host_failure(title,server_error[0]?server_error:"We couldn't find this PC on the local network.");ui_present();
        int key=wait_button();if(key&B_FLAG)return false;
        if(key&X_FLAG){host_details();continue;}
        if(key&Y_FLAG){if(forget_selected_host())return false;continue;}
        if(key&A_FLAG)refresh_server(); /* A new attempt requires an explicit user action. */
    }
    return server_ok;
}
static void art_update(const int *map,int count,int selected,int columns);
enum { HP_REFRESH=1,HP_WAKE,HP_STOP,HP_PAIR,HP_UNPAIR,HP_DETAILS,HP_SETTINGS };
/* Host options (Y on the PC's page): refresh, pair, wake, stop, unpair, details, host settings.
 * Returns false when the PC was removed. */
static bool host_options(bool *reload)
{
    struct ui_setting rows[8];int act[8],kinds[8],sel=0;
    for(;;) {
        if(navigation_pending>=0)return true;
        bool ready=server_ok && server.paired;int n=0;
#define HO_ROW(code,l,v,h) do{rows[n].label=l;rows[n].value=v;rows[n].help=h;kinds[n]=UI_OPTION_ACTION;act[n++]=code;}while(0)
        HO_ROW(HP_REFRESH,"Refresh",server_ok?"Online":"Offline",cfg.host);
        if(ready && server.current_game)HO_ROW(HP_STOP,"Stop app","Stop on PC","Stops the running app on this PC.");
        if(server_ok && !server.paired)HO_ROW(HP_PAIR,"Pair with host","Pair","Enter the PIN in Vibepollo or Sunshine.");
        HO_ROW(HP_WAKE,"Wake PC","Send packet","Needs Wake-on-LAN on the PC. Set the MAC in Host settings.");
        if(ready)HO_ROW(HP_UNPAIR,"Unpair","Remove pairing","Forget this console on this host.");
        HO_ROW(HP_DETAILS,"Details","Open","Name, software, address, pairing and capabilities.");
        HO_ROW(HP_SETTINGS,"Host settings","Open","Nickname, default host, automatic wake, MAC and removal.");
#undef HO_ROW
        kinds[n-2]=kinds[n-1]=UI_OPTION_OPEN;
        if(sel>=n)sel=n-1;
        ui_draw_settings_options("Host options",rows,kinds,n,sel);ui_present();
        int key=wait_button();
        if(navigation_pending>=0 || (key&B_FLAG))return true;
        if(key&UP_FLAG)sel=(sel+n-1)%n;
        if(key&DOWN_FLAG)sel=(sel+1)%n;
        if(!(key&A_FLAG))continue;
        int a=act[sel];
        if(a==HP_REFRESH){app_cache.valid=false;*reload=true;return true;}
        else if(a==HP_WAKE){if(wake_host()){*reload=true;return true;}}
        else if(a==HP_PAIR){do_pair();*reload=true;return true;}
        else if(a==HP_DETAILS)host_details();
        else if(a==HP_SETTINGS){manage_host();if(!cfg.host[0])return false;}
        else {
            if(a==HP_UNPAIR && !confirm_action("Unpair this console?","This PC will ask for a new PIN the next time.","Unpair"))continue;
            bool ok=false;
            run_busy(a==HP_STOP?"Stopping app":"Unpairing",NULL,a==HP_STOP?quit_task:unpair_task,&ok);
            if(!ok)message(ICON_ERROR,"Host request failed",gs_error());
            app_cache.valid=false;*reload=true;return true;
        }
    }
}
static void draw_host_apps(const char *title,int sel,int count)
{
    struct ui_app views[MAX_APPS];
    for(int i=0;i<count;i++) {
        views[i].name=apps[i].name;views[i].art=app_art[i];views[i].generation=art_generation[i];
        views[i].running=server.current_game==apps[i].id;views[i].favorite=false;
    }
    ui_draw_host_apps(title,views,count,sel);ui_focus_tick(plat_now_ms());ui_present();
}
/* One PC: its apps as tiles (A starts one), Stream Settings under them, Y for the host options. */
static void host_page(void)
{
    int location=ui_location_enter(host_display_name()),sel=0,seen=-1,map[MAX_APPS];
    bool load=true,dirty=true,art_on=false;
    for(;;) {
        settings_navigation_page=UI_HOME;ui_set_settings_context(UI_HOME,SETTINGS_PCS);
        if(navigation_pending>=0)break;
        if(load) {
            load=false;dirty=true;
            bool go=true;
            if(!server_ok){int i=selected_host_index();if(i>=0 && hosts.hosts[i].auto_wake)go=wake_host();}
            if(go)refresh_server();
            if(server_ok && !server.paired){do_pair();if(task_was_cancelled)break;refresh_server();}
            if(server_ok && server.paired && !app_list_cache_valid(&app_cache,host_key(),plat_now_ms())) {
                int count=-1;artwork_refresh_apps("Loading apps",&count);
                if(count>=0)app_count=count;
                else if(!task_was_cancelled)message(ICON_ERROR,gs_error_kind()==GS_ERROR_PERMISSION?"Permission required":"Couldn't load the app list",gs_error());
            }
            art_host_online=server_ok && server.paired;
            if(art_host_online && !art_on){art_pause(false);art_loader_start();art_on=true;}
        }
        int count=server_ok && server.paired?app_count:0;
        for(int i=0;i<count;i++)map[i]=i;
        if(sel>count)sel=count;
        if(art_worker && count)art_update(map,count,sel<count?sel:count-1,5);
        bool moving=ui_library_tick(plat_now_ms());
        if(dirty || moving || seen!=art_version){seen=art_version;dirty=false;draw_host_apps(host_display_name(),sel,count);}
        int key=input_menu_pressed();
        if(!key){if(ui_focus_tick(plat_now_ms()))ui_present();plat_sleep_ms(16);continue;}
        dirty=true;
        if(tab_key(key,UI_HOME) || (key&B_FLAG))break;
        if(key&Y_FLAG){
            bool remaining=host_options(&load);
            if(!remaining)break;
            continue;
        }
        if((key&LEFT_FLAG) && sel>0 && sel<count)sel--;
        if((key&RIGHT_FLAG) && sel<count-1)sel++;
        if((key&DOWN_FLAG) && sel<count)sel=count;
        if((key&UP_FLAG) && sel==count && count>0)sel=count-1;
        if(!(key&A_FLAG))continue;
        if(sel<count) {
            char name[64];snprintf(name,sizeof(name),"%s",apps[sel].name);
            stream(apps[sel].id,name);
            if(stream_return_home)break;
            refresh_server();
        } else {settings_initial_group=SETTINGS_STREAM;settings_menu();}
    }
    art_pause(false);
    ui_location_restore(location);
    settings_navigation_page=-1;ui_set_settings_context(-1,-1);
}
/* Home: the list of computers. A opens one PC's page. */
static void main_menu(void)
{
    int sel=0;bool dirty=true;
#ifdef _XBOX
    int last_pads=-1;time_t last_minute=-1;uint32_t status_checked=0;
#endif
    next_discovery=0;discovery_round=0;next_socket_retry=0;
    for(int i=0;i<32;i++)attempts[i].used=false;
    for(;;) {
        if(app_exit_pending)return;
        if(navigation_pending>=0) {
            int page=navigation_pending;navigation_pending=-1;discovery_pause();
            if(page==UI_SETTINGS)settings_menu();
            dirty=true;next_discovery=0;
        }
        if(stream_return_home){plat_shutdown_stage("Returned to Moonlight home screen\n");stream_return_home=false;dirty=true;}
        if(discovery_tick())dirty=true;
#ifdef _XBOX
        if(plat_now_ms()-status_checked>=1000){status_checked=plat_now_ms();
            int pads=input_connected_count();time_t minute=time(NULL)/60;
            if(pads!=last_pads || minute!=last_minute){last_pads=pads;last_minute=minute;dirty=true;}}
#endif
        if(sel>hosts.count)sel=hosts.count;
        if(dirty) {
            struct ui_setting rows[HOST_CACHE_MAX+1];char names[HOST_CACHE_MAX][96];
            for(int i=0;i<hosts.count;i++) {
                const struct cached_host *h=hosts.hosts+i;
                snprintf(names[i],sizeof(names[i]),"%s",h->alias[0]?h->alias:h->name[0]?h->name:h->ip);
                rows[i].label=names[i];rows[i].value=h->online?(h->paired?"Online / Paired":"Online / Unpaired"):"Offline";
                rows[i].help=h->ip;
            }
            rows[hosts.count].label="+ Add host manually";rows[hosts.count].value="IPv4";rows[hosts.count].help="Connect using a known IP address";
            ui_draw_hosts(rows,hosts.count+1,sel,cfg.mdns_discovery);ui_present();dirty=false;
        }
        int key=input_menu_pressed();
        if(!key){plat_sleep_ms(16);continue;}
        dirty=true;
        if(tab_key(key,UI_HOME))continue;
        if(key&UP_FLAG)sel=sel>0?sel-1:0;
        if(key&DOWN_FLAG)sel=sel<hosts.count?sel+1:sel;
        if(key&Y_FLAG) {
            next_discovery=0;discovery_round=0;next_socket_retry=0;
            for(int i=0;i<32;i++)attempts[i].used=false;
        }
        if(!(key&A_FLAG))continue;
        discovery_pause();
        if(sel<hosts.count) {
            const char *ip=hosts.hosts[sel].ip;
            if(strcmp(cfg.host,ip) || strcmp(cfg.host_uuid,hosts.hosts[sel].uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[sel].uuid);config_save(&cfg);clear_apps();server_ok=false;}
            host_page();
        } else {
            char ip[64];snprintf(ip,sizeof(ip),"%s",cfg.host);
            if(edit_ip(ip,sizeof(ip))){snprintf(cfg.host,sizeof(cfg.host),"%s",ip);cfg.host_uuid[0]=0;config_save(&cfg);clear_apps();host_page();}
        }
        if(host_cache_save_failed)message(ICON_INFO,"Host kept for this session","Could not save hosts.tsv. Check storage permissions.");
        next_discovery=0;
    }
}

/* ------------------------------------------------------------ startup */

#ifndef _XBOX
struct identity_job { bool ok; };
#endif

static void identity_status(const char *msg)
{
    (void)msg;   /* shown through the splash's fixed text instead */
}

static void *identity_task(void *arg)
{
    struct identity_job *j = (struct identity_job *)arg;
    j->ok = crypto_load_identity(&identity, identity_status);
    return NULL;
}

static void draw_splash_task(void *ctx, uint32_t t)
{
    ui_draw_splash((const char *)ctx, t);
}

void app_main(void)
{
    struct identity_job ij;

#ifdef _XBOX
    aurora_direct_active=plat_direct_launch_read(&aurora_direct_data);
    if(aurora_direct_active)plat_direct_launch_stage("launch data delivered to app_main");
#endif
    config_load(&cfg);
    art_persistent_enabled=cfg.artwork_cache_enabled;art_budget_mb=cfg.artwork_cache_mb;
#ifdef _XBOX
    if(!cfg.aurora_enabled || !cfg.aurora_direct_enabled)aurora_direct_active=false;
    plat_direct_launch_stage(aurora_direct_active?"direct launch enabled by settings":"normal mode after settings");
    if(!aurora_direct_active)plat_prepare_video();
#endif
    ui_set_language(cfg.language);
    ui_set_appearance(cfg.ui_background,cfg.ui_accent);ui_set_motion(cfg.ui_motion);ui_set_stream_hud(cfg.stream_menu_style,cfg.mouse_hud);
    {size_t bytes=0;char *encoded=storage_read("home-wallpaper.png",&bytes);
     int width=0,height=0;uint32_t *pixels=wallpaper_decode((const unsigned char*)encoded,bytes,&width,&height);
     if(pixels){ui_home_set_user_wallpaper(pixels,width,height);free(pixels);}
     free(encoded);}
    plat_fixup_config(&cfg);
    char *saved_hosts=storage_read("hosts.tsv",NULL);host_cache_decode(&hosts,saved_hosts);free(saved_hosts);
#ifdef _XBOX
    if(aurora_direct_active)plat_direct_launch_stage("saved hosts loaded");
#endif
    if(cfg.host_uuid[0])for(int i=0;i<hosts.count;i++)if(wake_identity(cfg.host_uuid,hosts.hosts[i].uuid)){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);break;}
    if(cfg.host[0]) {
        bool found=false;for(int i=0;i<hosts.count;i++)if(!strcmp(hosts.hosts[i].ip,cfg.host))found=true;
        if(!found) {struct cached_host h;memset(&h,0,sizeof(h));snprintf(h.ip,sizeof(h.ip),"%s",cfg.host);h.port=47989;host_cache_upsert(&hosts,&h);}
    } else if(hosts.count){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[0].ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[0].uuid);}
#ifdef _XBOX
    if(aurora_direct_active) {
        bool open_home=aurora_direct_execute();
        aurora_direct_active=false;
        if(!open_home)plat_exit_to_dashboard();
        plat_prepare_video();
    }
#endif
    char *saved_history=storage_read("sessions.tsv",NULL);history_decode(&session_history,saved_history);free(saved_history);
    char *saved_favorites=storage_read("favorites.tsv",NULL);library_favorites_decode(&favorites,saved_favorites);free(saved_favorites);
    errno=0;char *bindings_text=storage_read("game-bindings.tsv",NULL);int bindings_error=errno;bindings_decode(&game_bindings,bindings_text);if(!bindings_text && bindings_error!=ENOENT)game_bindings.read_only=true;free(bindings_text);
    {struct user_profiles p;memset(&p,0,sizeof(p));config_profiles_load(&p);
     if(!profile_links_recover(&p,&game_bindings,&cfg))message(ICON_ERROR,"Profile not saved","Pending profile update could not be recovered. Check storage before managing profiles.");}
    for(int i=0;i<hosts.count;i++)if(hosts.hosts[i].is_default){snprintf(cfg.host,sizeof(cfg.host),"%s",hosts.hosts[i].ip);snprintf(cfg.host_uuid,sizeof(cfg.host_uuid),"%s",hosts.hosts[i].uuid);break;}
    plat_diagnostics_configure(cfg.diagnostic_log);
    ui_set_exit_shortcut(cfg.quit_combo);
    perf_begin(cfg.diagnostic_log || cfg.stats_overlay);

    if (!have_identity && !crypto_init()) {
        message(ICON_ERROR, "Crypto init failed", "The random number generator couldn't be seeded.");
        for (;;)
            plat_sleep_ms(1000);
    }
    if(!have_identity) {
        ij.ok = false;
        run_task(identity_task, &ij, draw_splash_task, (void *)"Preparing this console's client certificate...");
        have_identity = ij.ok;
        if (have_identity)gs_init(&identity);
        else message(ICON_ERROR, "No client certificate", "The certificate couldn't be created, so pairing isn't possible.");
    }

#ifdef _XBOX
    audio_menu_configure(cfg.menu_sounds,cfg.menu_volume);
#endif
    main_menu();
    stop_art_loader(&art_worker);ui_cover_dispose(&art_cache);
#ifdef _XBOX
    audio_menu_shutdown();
    if(app_exit_pending) {
        if(!config_save(&cfg))plat_log("[APP] Settings save failed before dashboard exit\n");
        plat_exit_to_dashboard();
    }
#endif
}

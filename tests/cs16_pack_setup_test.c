#include "helix/game/ihost_facade.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

#undef NDEBUG
#include <assert.h>

extern int helix_game_server(const hxHostFacade* host);
extern int helix_game_client(const hxHostFacade* host);

static int weapon_calls;
static const char* glock_lookup;
static const char* famas_lookup;
static const char* usp_lookup;
static const char* burst_lookup;
static int glock_seen;
static int famas_seen;
static int usp_seen;
static int burst_seen;
static int knife_seen;
static int knife_slash, knife_slash_back, knife_stab, knife_stab_back, knife_stab_ms;
static const char* knife_slash_sound;
static const char* knife_slash2_sound;
static const char* knife_stab_sound;
static int item_calls;
static int sim_calls;
static int vfs_calls;
static int rules_fail;
static const char* rules_text;

static int HELIX_HOST_CALL accept_weapon(void* context, const hxWeaponDesc* desc) {
    (void)context;
    ++weapon_calls;
    if (!desc || !desc->name) return 1;
    const uint32_t lookup_at = (uint32_t)offsetof(hxWeaponDesc, lookup);
    const char* lookup = desc->struct_size >= lookup_at + sizeof(desc->lookup) ? desc->lookup : NULL;
    if (!strcmp(desc->name, "cs16.glock18")) {
        glock_seen = 1; glock_lookup = lookup;
        assert(desc->struct_size >= offsetof(hxWeaponDesc, ads_kick_recover) + sizeof(desc->ads_kick_recover));
        assert(desc->kick_pitch_max < 0.f && desc->kick_recover > 0.f);
    }
    else if (!strcmp(desc->name, "cs16.famas")) { famas_seen = 1; famas_lookup = lookup; }
    else if (!strcmp(desc->name, "cs16.usp")) { usp_seen = 1; usp_lookup = lookup; }
    else if (!strcmp(desc->name, "cs16.glock18_burst")) {
        burst_seen = 1;
        burst_lookup = lookup;
        assert(desc->struct_size >= offsetof(hxWeaponDesc, burst_count) + sizeof(desc->burst_count));
        assert(desc->burst_interval_ms == 65 && desc->burst_count == 3);
    } else if (!strcmp(desc->name, "cs16.famas_burst")) {
        assert(desc->struct_size >= offsetof(hxWeaponDesc, burst_count) + sizeof(desc->burst_count));
        assert(desc->burst_interval_ms == 55 && desc->burst_count == 3);
    }
    else if (!strcmp(desc->name, "cs16.knife")) {
        const uint32_t stab_at = (uint32_t)offsetof(hxWeaponDesc, melee_stab_ms);
        knife_seen = 1;
        if (desc->struct_size >= offsetof(hxWeaponDesc, ads_kick_recover) + sizeof(desc->ads_kick_recover))
            assert(desc->kick_pitch_min == 0.f && desc->kick_recover == 0.f);
        if (desc->struct_size >= stab_at + sizeof(desc->melee_stab_ms)) {
            knife_slash = desc->melee_slash;
            knife_slash_back = desc->melee_slash_back;
            knife_stab = desc->melee_stab;
            knife_stab_back = desc->melee_stab_back;
            knife_stab_ms = desc->melee_stab_ms;
            knife_slash_sound = desc->melee_slash_sound;
            knife_slash2_sound = desc->melee_slash2_sound;
            knife_stab_sound = desc->melee_stab_sound;
        }
    }
    return 1;
}
static int HELIX_HOST_CALL accept_item(void* context, const hxItemDesc* desc) {
    (void)context;
    (void)desc;
    ++item_calls;
    return 1;
}
static int HELIX_HOST_CALL accept_sim(void* context, const hxSimulationController* ctrl) {
    (void)context;
    (void)ctrl;
    ++sim_calls;
    return 1;
}
static int HELIX_HOST_CALL canary_vfs(void* context, const char* game) {
    (void)context;
    (void)game;
    ++vfs_calls;
    return 1;
}
static int HELIX_HOST_CALL store_rules(void* context, const char* text) {
    (void)context;
    rules_text = text;
    return rules_fail ? 0 : 1;
}

static void reset(void) {
    weapon_calls = item_calls = sim_calls = vfs_calls = 0;
    glock_lookup = famas_lookup = usp_lookup = burst_lookup = NULL;
    glock_seen = famas_seen = usp_seen = burst_seen = knife_seen = 0;
    knife_slash = knife_slash_back = knife_stab = knife_stab_back = knife_stab_ms = 0;
    knife_slash_sound = knife_slash2_sound = knife_stab_sound = NULL;
    rules_fail = 0;
    rules_text = NULL;
}

static void fill_host(hxHostFacade* host, hxPackService* pack, hxVfsService* vfs, hxSimulationService* sim) {
    memset(host, 0, sizeof(*host));
    memset(pack, 0, sizeof(*pack));
    memset(vfs, 0, sizeof(*vfs));
    memset(sim, 0, sizeof(*sim));
    host->version = HELIX_HOST_FACADE_VERSION;
    host->struct_size = sizeof(*host);
    host->pack = pack;
    host->vfs = vfs;
    host->simulation = sim;
    pack->version = HELIX_PACK_SERVICE_VERSION;
    pack->struct_size = sizeof(*pack);
    pack->set_rules = store_rules;
    pack->define_weapon = accept_weapon;
    pack->define_item = accept_item;
    vfs->version = HELIX_VFS_SERVICE_VERSION;
    vfs->struct_size = offsetof(hxVfsService, add_game_layer);
    vfs->add_game_layer = canary_vfs;
    sim->version = HELIX_SIMULATION_SERVICE_VERSION;
    sim->struct_size = sizeof(*sim);
    sim->register_controller = accept_sim;
}

static void test_short_weapon_table_is_not_read(void) {
    hxHostFacade host;
    hxPackService pack;
    hxVfsService vfs;
    hxSimulationService sim;
    reset();
    fill_host(&host, &pack, &vfs, &sim);
    pack.struct_size = offsetof(hxPackService, define_weapon);
    assert(helix_game_server(&host) == 0);
    assert(weapon_calls == 0);
    assert(item_calls == 0);
    assert(sim_calls == 0);
    assert(vfs_calls == 0);
}

static void test_rules_failure_stops_setup(void) {
    hxHostFacade host;
    hxPackService pack;
    hxVfsService vfs;
    hxSimulationService sim;
    reset();
    fill_host(&host, &pack, &vfs, &sim);
    rules_fail = 1;
    assert(helix_game_server(&host) == 0);
    assert(weapon_calls == 0);
    assert(sim_calls == 0);
}

static void test_optional_item_and_simulation_tails(void) {
    hxHostFacade host;
    hxPackService pack;
    hxVfsService vfs;
    hxSimulationService sim;
    reset();
    fill_host(&host, &pack, &vfs, &sim);
    pack.struct_size = offsetof(hxPackService, define_item);
    host.struct_size = offsetof(hxHostFacade, simulation);
    assert(helix_game_server(&host) == 1);
    assert(weapon_calls > 0);
    assert(item_calls == 0);
    assert(sim_calls == 0);
    assert(vfs_calls == 0);
    assert(rules_text && strstr(rules_text, "mapprefixes=de_:de,cs_:cs,as_:as"));
    assert(strstr(rules_text, "viewfx=he_sprite:cs16.hegrenade,flash:flash,smoke:cs16.smokegrenade,nightvision:ui_cs16_nvg,bomb_led:particle/cs16_c4_led,flashlight:ui_cs16_flashlight,lighting:classic"));
    assert(strstr(rules_text, "stance=noprone"));
    assert(strstr(rules_text, "spectator=ui_cs16_spectator_target"));
    assert(strstr(rules_text, "hudreset=ui_cs16_armor:0,ui_cs16_motd:,ui_cs16_flashlight_charge:100"));
    assert(strstr(rules_text, "weaponroll=cs16."));
    assert(strstr(rules_text, "weaponswitch=cs16."));
    assert(strstr(rules_text, "botpenetration=1\n"));
    assert(strstr(rules_text, "penetration=prefix:cs16.,name:cs16.awp:52,category:sniper:42,category:rifle:32,category:heavy:32,name:cs16.deagle:24"));
    assert(strstr(rules_text, "viewmodel=prefix:cs16.,suffix:_burst,suffix:_silenced,rename:elites:elite,fallback:glock18:v_glock,fallback:glock18_burst:v_glock"));
    assert(strstr(rules_text, "viewclip=prefix:cs16.,suffix:_silenced,idle:cs16.glock18,idle:cs16.glock18_burst,idle:cs16.famas,idle:cs16.famas_burst"));
    assert(glock_seen && glock_lookup && !strcmp(glock_lookup, "glock"));
    assert(famas_seen && famas_lookup && !strcmp(famas_lookup, "clarion"));
    assert(usp_seen && !usp_lookup);
    assert(burst_seen && !burst_lookup);
    assert(knife_seen && knife_slash == 25 && knife_slash_back == 40 && knife_stab == 65 && knife_stab_back == 195 && knife_stab_ms == 1000);
    assert(knife_slash_sound && !strcmp(knife_slash_sound, "weapons/knife_slash1"));
    assert(knife_slash2_sound && !strcmp(knife_slash2_sound, "weapons/knife_slash2"));
    assert(knife_stab_sound && !strcmp(knife_stab_sound, "weapons/knife_stab"));
}

static void test_server_registers_simulation_client_does_not(void) {
    hxHostFacade host;
    hxPackService pack;
    hxVfsService vfs;
    hxSimulationService sim;
    reset();
    fill_host(&host, &pack, &vfs, &sim);
    assert(helix_game_client(&host) == 1);
    assert(sim_calls == 0);
    assert(weapon_calls > 0);
    reset();
    fill_host(&host, &pack, &vfs, &sim);
    assert(helix_game_server(&host) == 1);
    assert(sim_calls == 1);
    assert(item_calls > 0);
    assert(vfs_calls == 0);
}

int main(void) {
    test_short_weapon_table_is_not_read();
    test_rules_failure_stops_setup();
    test_optional_item_and_simulation_tails();
    test_server_registers_simulation_client_does_not();
    puts("ok");
    return 0;
}

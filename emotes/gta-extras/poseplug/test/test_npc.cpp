// Exercise the real slot maintenance with fake game memory; never attaches to a game.
#include "../src/plugin.cpp"
#include <array>
static std::array<uint8_t, 0x200> fake_state{};
static std::array<uint8_t, 0x80> fake_group{};
static int fake_ped = 1;
static bool fake_present = true;
static std::string last_status;
static vise_status_t VISE_CALL fake_emit(void*,vise_str_view_t,vise_str_view_t payload,uint32_t) {
    last_status.assign(payload.data,payload.len);return VISE_OK;
}
static void* fake_entity(const void*) { return fake_present?&fake_ped:nullptr; }
static void* fake_skeleton(void*) { return fake_state.data(); }
static int fake_bone(void*, uint32_t) { return 0; }
static Active* active(int cached_bones, int prepared) {
    auto* a = new Active();
    a->clip_ref = std::make_shared<Clip>(); a->clip = a->clip_ref.get(); a->clip_name = "floss";
    a->state = fake_state.data(); a->ped = &fake_ped; a->prep.store(prepared);
    a->skel.parent.assign(cached_bones, -1); a->t_start = anim_now_s() - 10;
    a->t_created = anim_now_s() - 3; a->reported.store(prepared == 1);
    return a;
}
int main() {
    vise_host_api_v1 host{};host.size=sizeof(host);host.emit_event=&fake_emit;g.host=vise::Host(&host);
    *reinterpret_cast<uint32_t*>(fake_state.data()+0x14)=1;
    *reinterpret_cast<uint8_t**>(fake_state.data()+0x18)=fake_group.data();
    *reinterpret_cast<uint16_t*>(fake_group.data()+0x6c)=8;
    g.handle_to_entity=&fake_entity; g.ped_skeleton=&fake_skeleton; g.bone_index=&fake_bone;
    int failed=0; bool logged=false;
    Slot slot;
    Active* old=active(7,1); const double start=old->t_start; slot.cur.store(old);
    tick_slot(slot,1,logged);
    const bool rebound=slot.cur.load()!=old && slot.cur.load()->t_start==start;
    std::printf("in-place LOD bone-count change rebinds without losing phase: %s\n",rebound?"PASS":"FAIL");
    failed+=!rebound; retire_slot(slot);
    Active* pending=active(0,0);pending->t_created=anim_now_s()-4;slot.cur.store(pending);last_status.clear();
    const double pending_start=pending->t_start;
    tick_slot(slot,1,logged);
    const bool rearmed=slot.cur.load()!=pending && slot.cur.load()->t_start==pending_start && last_status.empty();
    std::printf("NPC without a pose pass re-arms in phase without claiming playback: %s\n",rearmed?"PASS":"FAIL");
    failed+=!rearmed; retire_slot(slot);
    Active* disappearing=active(8,1);const double disappearing_start=disappearing->t_start;
    slot.cur.store(disappearing);fake_present=false;tick_slot(slot,1,logged);fake_present=true;
    const bool dormant=slot.cur.load()!=disappearing && slot.cur.load()->state==nullptr &&
        slot.cur.load()->t_start==disappearing_start;
    std::printf("an unresolved NPC handle stops using the old skeleton and stays in sync: %s\n",dormant?"PASS":"FAIL");
    failed+=!dormant;retire_slot(slot);
    Active* applied=active(8,1);applied->reported=false;applied->calls=1;
    applied->pose_applied=true;applied->written=0;slot.cur.store(applied);last_status.clear();
    tick_slot(slot,1,logged);
    const bool ready=last_status.find("\"ok\":\"1\"")!=std::string::npos;
    std::printf("a later empty pass does not erase successful playback: %s\n",ready?"PASS":"FAIL");
    failed+=!ready;retire_slot(slot);
    for(Active* a:g.retired)delete a;
    g.retired.clear();
    return failed?1:0;
}

#include "stdafx.h"
#include "Actor.h"
#include "actor_anim_defs.h"

#include "hudmanager.h"
#include "UI.h"
#include "weapon.h"
#include "inventory.h"
#include "missile.h"
#include "level.h"
#ifdef DEBUG
#include "PHDebug.h"
#endif
#include "hit.h"
#include "PHDestroyable.h"
#include "Car.h"
#include "..\Include/xrRender/KinematicsAnimated.h"
#include "clsid_game.h"
#include "ai_object_location.h"
#include "game_cl_base.h"
#include "../xr_3da/Motion.h"
#include "artifact.h"
#include "IKLimbsController.h"
#include "player_hud.h"

static const float y_spin0_factor = 0.0f;
static const float y_spin1_factor = 0.4f;
static const float y_shoulder_factor = 0.4f;
static const float y_head_factor = 0.2f;
static const float p_spin0_factor = 0.0f;
static const float p_spin1_factor = 0.2f;
static const float p_shoulder_factor = 0.7f;
static const float p_head_factor = 0.1f;
static const float r_spin0_factor = 0.3f;
static const float r_spin1_factor = 0.3f;
static const float r_shoulder_factor = 0.2f;
static const float r_head_factor = 0.2f;

void CActor::Spin0Callback(CBoneInstance* B)
{
    CActor* A = static_cast<CActor*>(B->callback_param());
    VERIFY(A);

    Fmatrix spin;
    float bone_yaw = angle_normalize_signed(A->r_torso.yaw - A->r_model_yaw - A->r_model_yaw_delta) * y_spin0_factor;
    float bone_pitch = angle_normalize_signed(A->r_torso.pitch) * p_spin0_factor;
    float bone_roll = angle_normalize_signed(A->r_torso.roll) * r_spin0_factor;
    Fvector c = B->mTransform.c;
    spin.setXYZ(-bone_pitch, bone_yaw, bone_roll);
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}
void CActor::Spin1Callback(CBoneInstance* B)
{
    CActor* A = static_cast<CActor*>(B->callback_param());
    VERIFY(A);

    Fmatrix spin;
    float bone_yaw = angle_normalize_signed(A->r_torso.yaw - A->r_model_yaw - A->r_model_yaw_delta) * y_spin1_factor;
    float bone_pitch = angle_normalize_signed(A->r_torso.pitch) * p_spin1_factor;
    float bone_roll = angle_normalize_signed(A->r_torso.roll) * r_spin1_factor;
    Fvector c = B->mTransform.c;
    spin.setXYZ(-bone_pitch, bone_yaw, bone_roll);
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}
void CActor::ShoulderCallback(CBoneInstance* B)
{
    CActor* A = static_cast<CActor*>(B->callback_param());
    VERIFY(A);
    Fmatrix spin;
    float bone_yaw = angle_normalize_signed(A->r_torso.yaw - A->r_model_yaw - A->r_model_yaw_delta) * y_shoulder_factor;
    float bone_pitch = angle_normalize_signed(A->r_torso.pitch) * p_shoulder_factor;
    float bone_roll = angle_normalize_signed(A->r_torso.roll) * r_shoulder_factor;
    Fvector c = B->mTransform.c;
    spin.setXYZ(-bone_pitch, bone_yaw, bone_roll);
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}
void CActor::HeadCallback(CBoneInstance* B)
{
    CActor* A = static_cast<CActor*>(B->callback_param());
    VERIFY(A);
    Fmatrix spin;
    float bone_yaw = angle_normalize_signed(A->r_torso.yaw - A->r_model_yaw - A->r_model_yaw_delta) * y_head_factor;
    float bone_pitch = angle_normalize_signed(A->r_torso.pitch) * p_head_factor;
    float bone_roll = angle_normalize_signed(A->r_torso.roll) * r_head_factor;
    Fvector c = B->mTransform.c;
    spin.setXYZ(-bone_pitch, bone_yaw, bone_roll);
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}

void CActor::VehicleHeadCallback(CBoneInstance* B)
{
    CActor* A = static_cast<CActor*>(B->callback_param());
    VERIFY(A);
    Fmatrix spin;
    float bone_yaw = angle_normalize_signed(A->r_torso.yaw) * 0.75f;
    float bone_pitch = angle_normalize_signed(A->r_torso.pitch) * 0.75f;
    float bone_roll = angle_normalize_signed(A->r_torso.roll) * r_head_factor;
    Fvector c = B->mTransform.c;
    spin.setHPB(bone_yaw, bone_pitch, -bone_roll);
    B->mTransform.mulA_43(spin);
    B->mTransform.c = c;
}

void STorsoWpn::Create(IKinematicsAnimated* K, LPCSTR base0, LPCSTR base1)
{
    char buf[128];
    if (!xr_strcmp(base0, "norm") && !xr_strcmp(base1, "_0"))
        moving[eIdle] = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso_5_aim_1"));
    else
        moving[eIdle] = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_aim_1"));
    moving[eWalk] = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_aim_2"));
    moving[eRun] = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_aim_3"));
    moving[eSprint] = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_escape_0"));
    zoom = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_aim_0"));
    holster = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_holster_0"));
    draw = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_draw_0"));
    reload = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_reload_0"));
    reload_1 = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_reload_1"));
    reload_2 = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_reload_2"));
    drop = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_drop_0"));
    attack = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_attack_1"));
    attack_zoom = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_attack_0"));
    fire_idle = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_attack_1"));
    fire_end = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_torso", base1, "_attack_2"));
    all_attack_0 = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_all", base1, "_attack_0"));
    all_attack_1 = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_all", base1, "_attack_1"));
    all_attack_2 = K->ID_Cycle_Safe(strconcat(sizeof(buf), buf, base0, "_all", base1, "_attack_2"));
}
void SAnimState::Create(IKinematicsAnimated* K, LPCSTR base0, LPCSTR base1)
{
    char buf[128];
    legs_fwd = K->ID_Cycle(strconcat(sizeof(buf), buf, base0, base1, "_fwd_0"));
    legs_back = K->ID_Cycle(strconcat(sizeof(buf), buf, base0, base1, "_back_0"));
    legs_ls = K->ID_Cycle(strconcat(sizeof(buf), buf, base0, base1, "_ls_0"));
    legs_rs = K->ID_Cycle(strconcat(sizeof(buf), buf, base0, base1, "_rs_0"));
}

void SActorState::CreateClimb(IKinematicsAnimated* K)
{
    string128 buf, buf1;
    string16 base;

    // climb anims
    strcpy_s(base, "cl");
    legs_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_idle_1"));
    m_torso_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_torso_0_aim_0"));
    m_walk.Create(K, base, "_run");
    m_run.Create(K, base, "_run");

    // norm anims
    strcpy_s(base, "norm");
    legs_turn = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_turn"));
    death = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_death_0"));
    m_torso[0].Create(K, base, "_1");
    m_torso[1].Create(K, base, "_2");
    m_torso[2].Create(K, base, "_3");
    m_torso[3].Create(K, base, "_4");
    m_torso[4].Create(K, base, "_5");
    m_torso[5].Create(K, base, "_6");
    m_torso[6].Create(K, base, "_7");
    m_torso[7].Create(K, base, "_8");
    m_torso[8].Create(K, base, "_9");
    m_torso[9].Create(K, base, "_10");
    m_torso[10].Create(K, base, "_11");
    m_torso[11].Create(K, base, "_12");
    m_torso[12].Create(K, base, "_13");
    m_torso[13].Create(K, base, "_0");

    m_head_idle.invalidate(); /// K->ID_Cycle("head_idle_0");
    jump_begin = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_begin"));
    jump_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_idle"));
    landing[0] = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_end"));
    landing[1] = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_end_1"));

    for (int k = 0; k < 12; ++k)
        m_damage[k] = K->ID_FX(strconcat(sizeof(buf), buf, base, "_damage_", _itoa(k, buf1, 10)));
}

void SActorState::Create(IKinematicsAnimated* K, LPCSTR base)
{
    string128 buf, buf1;
    legs_turn = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_turn"));
    legs_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_idle_0"));
    death = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_death_0"));

    m_walk.Create(K, base, "_walk");
    m_run.Create(K, base, "_run");

    m_torso[0].Create(K, base, "_1");
    m_torso[1].Create(K, base, "_2");
    m_torso[2].Create(K, base, "_3");
    m_torso[3].Create(K, base, "_4");
    m_torso[4].Create(K, base, "_5");
    m_torso[5].Create(K, base, "_6");
    m_torso[6].Create(K, base, "_7");
    m_torso[7].Create(K, base, "_8");
    m_torso[8].Create(K, base, "_9");
    m_torso[9].Create(K, base, "_10");
    m_torso[10].Create(K, base, "_11");
    m_torso[11].Create(K, base, "_12");
    m_torso[12].Create(K, base, "_13");
    m_torso[13].Create(K, base, "_0");

    m_torso_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_torso_5_aim_0"));
    m_head_idle = K->ID_Cycle("head_idle_0");
    jump_begin = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_begin"));
    jump_idle = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_idle"));
    landing[0] = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_end"));
    landing[1] = K->ID_Cycle(strconcat(sizeof(buf), buf, base, "_jump_end_1"));

    for (int k = 0; k < 12; ++k)
        m_damage[k] = K->ID_FX(strconcat(sizeof(buf), buf, base, "_damage_", _itoa(k, buf1, 10)));
}

void SActorSprintState::Create(IKinematicsAnimated* K)
{
    // leg anims
    legs_fwd = K->ID_Cycle("norm_escape_00");
    legs_ls = K->ID_Cycle("norm_escape_ls_00");
    legs_rs = K->ID_Cycle("norm_escape_rs_00");
}

void SActorMotions::Create(IKinematicsAnimated* V)
{
    m_dead_stop = V->ID_Cycle("norm_dead_stop_0");

    m_normal.Create(V, "norm");
    m_crouch.Create(V, "cr");
    // m_climb.Create	(V,"cr");
    m_climb.CreateClimb(V);
    m_sprint.Create(V);
}

void SActorVehicleAnims::Create(IKinematicsAnimated* V)
{
    for (u16 i = 0; TYPES_NUMBER > i; ++i)
        m_vehicles_type_collections[i].Create(V, i);
}

SVehicleAnimCollection::SVehicleAnimCollection()
{
    for (u16 i = 0; MAX_IDLES > i; ++i)
        idles[i].invalidate();
    idles_num = 0;
    steer_left.invalidate();
    steer_right.invalidate();
}

void SVehicleAnimCollection::Create(IKinematicsAnimated* V, u16 num)
{
    string128 buf, buff1, buff2;
    strconcat(sizeof(buff1), buff1, _itoa(num, buf, 10), "_");
    steer_left = V->ID_Cycle(strconcat(sizeof(buf), buf, "steering_idle_", buff1, "ls"));
    steer_right = V->ID_Cycle(strconcat(sizeof(buf), buf, "steering_idle_", buff1, "rs"));

    for (int i = 0; MAX_IDLES > i; ++i)
    {
        idles[i] = V->ID_Cycle_Safe(strconcat(sizeof(buf), buf, "steering_idle_", buff1, _itoa(i, buff2, 10)));
        if (idles[i])
            idles_num++;
        else
            break;
    }
}

void CActor::steer_Vehicle(float angle)
{
    if (!m_holder)
        return;
    CCar* car = smart_cast<CCar*>(m_holder);
    u16 anim_type = car->DriverAnimationType();
    SVehicleAnimCollection& anims = m_vehicle_anims->m_vehicles_type_collections[anim_type];
    if (angle == 0.f)
        smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(anims.idles[0]);
    else if (angle > 0.f)
        smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(anims.steer_right);
    else
        smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(anims.steer_left);
}

void legs_play_callback(CBlend* blend)
{
    CActor* object = (CActor*)blend->CallbackParam;
    VERIFY(object);
    object->m_current_legs.invalidate();
}

void CActor::g_SetSprintAnimation(u32 mstate_rl, MotionID& head, MotionID& torso, MotionID& legs)
{
    SActorSprintState& sprint = m_anims->m_sprint;

    if (mstate_rl & mcFwd)
        legs = sprint.legs_fwd;
    else if (mstate_rl & mcLStrafe)
        legs = sprint.legs_ls;
    else if (mstate_rl & mcRStrafe)
        legs = sprint.legs_rs;
}

#ifdef DEBUG
BOOL g_ShowAnimationInfo = TRUE;
constexpr const char* mov_state[] = {
    "idle",
    "walk",
    "run",
    "sprint",
};
#endif

// COOP: which NPC item animation an item's use looks like (state_mgr_animation_list: item_1 sausage, item_2 bread,
// item_3 cigarette, item_4 bottle, item_5 something held in front - the stand-in for medkits, bandages, pills)
void CActor::coop_use_prop_set(u32 i, LPCSTR visual, LPCSTR bone, const Fvector& hpb, const Fvector& pos, u32 from_ms, u32 to_ms)
{
    CoopUseProp& p = m_coop_use_props[i];
    p.from_ms = from_ms;
    p.to_ms = to_ms;
    const shared_str key = visual ? visual : "";
    if (!p.vis || p.key != key)
    {
        if (p.vis)
            ::Render->model_Delete(p.vis);
        p.vis = nullptr;
        p.key = key;
        if (visual && visual[0])
            p.vis = ::Render->model_Create(visual);
    }
    p.ofs.setHPB(hpb.x, hpb.y, hpb.z);
    p.ofs.c = pos;
    p.bone = u16(-1);
    if (p.vis && bone)
        if (IKinematics* K = smart_cast<IKinematics*>(Visual()))
            p.bone = K->LL_BoneID(bone);
}

// COOP: which use animation an item gets: 1 food (sausage), 2 bread, 3 smoke, 4 drink, 5 medkit / injector (antirad),
// 6 bandage, 7 pills, 8 repair kit, 9 canned food, 10 PDA open, 11 guitar, 12 harmonica (10-12 loop until "!stop"),
// 13 antirad (GA's injector gun, a shot in the thigh; the medkit animation if that clip is missing);
// 0 = none (anything else usable: books, firmware, gadgets)
u8 CActor::coop_use_kind(LPCSTR section)
{
    struct K { LPCSTR part; u8 kind; };
    static const K names[] = {{"vodka", 4}, {"energy", 4}, {"drink", 4}, {"water", 4}, {"voda", 4}, {"beer", 4}, {"pivo", 4}, {"kefir", 4},
                              {"samogon", 4}, {"glass", 4}, {"juice", 4}, {"sok", 4}, {"kvas", 4}, {"moloko", 4}, {"milk", 4}, {"tea", 4},
                              {"chai", 4}, {"flask", 4}, {"bottle", 4}, {"bread", 2}, {"hleb", 2}, {"sigar", 3}, {"cigar", 3}, {"papiros", 3},
                              {"tabak", 3}, {"smoke", 3}, {"kolbasa", 1}, {"sausage", 1}, {"conserv", 9}, {"tushenka", 9}, {"repair_kit", 8}, {"remkit", 8}, {"device_pda", 10}, {"guitar", 11}, {"harmonica", 12}, {"meat", 1},
                              {"bandage", 6}, {"bint", 6}, {"antirad", 13}, {"medkit", 5}, {"aptech", 5}, {"dix", 7}, {"bipsizon", 7},
                              {"yod", 7}, {"antidot", 7}, {"pill", 7}, {"tablet", 7}};
    for (const K& k : names)
        if (strstr(section, k.part))
            return k.kind;
    const shared_str cls = pSettings->line_exist(section, "class") ? pSettings->r_string(section, "class") : "";
    if (cls == "II_BANDG")
        return 6;
    if (cls == "II_MEDKI")
        return 5;
    if (pSettings->line_exist(section, "visual") && strstr(pSettings->r_string(section, "visual"), "medical\\drug_"))
        return 7;
    if (cls == "II_BOTTL")
        return 4;
    return 0;
}

void CActor::coop_use_anim_start(LPCSTR section)
{
    if (!xr_strcmp(section, "!stop")) // a loop ended (the PDA closed, the music over)
    {
        if (m_coop_use_end)
            m_coop_use_end = Device.dwTimeGlobal;
        Msg("* COOP: player [%u] ends its loop (kind %u)", ID(), u32(m_coop_use_kind));
        coop_use_prop_set(0, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
        return;
    }
    u8 kind = coop_use_kind(section);
    if (!kind) // not food or medicine (books, PDAs, firmware, the guitar, repair kits...): no animation
        return;
    if (kind == 13 && !(smart_cast<IKinematicsAnimated*>(Visual()) && smart_cast<IKinematicsAnimated*>(Visual())->ID_Cycle_Safe("coop_antirad_0").valid()))
        kind = 5;
    // the props. Co-op's own animations (meshes\actors\coop_use_animation.omf) come with their own props, placed in
    // Blender (tools\anim\props.py prints these offsets): the medkit (or antirad box) in the left hand + a syringe in the
    // right (a shot in the left upper arm); a bandage roll in the right hand, wrapped round the left forearm; a pill tube
    // in the left hand (a pill to the mouth)
    IKinematicsAnimated* KA = smart_cast<IKinematicsAnimated*>(Visual());
    LPCSTR item_visual = pSettings->line_exist(section, "visual") ? pSettings->r_string(section, "visual") : nullptr;
    if (kind == 13)
    {
        // antirad: GA's injector gun (coop_injector, from its first-person antirad model) in the right hand, the needle
        // into the inside of the left forearm, held up in front, as in GA's first-person antirad. Held in the fist like a
        // pistol, the needle along the hand's +x; the clip aims the hand (tools\anim\props_ar.py, author.py)
        coop_use_prop_set(0, "actors\\coop_props\\coop_injector", "bip01_r_hand", Fvector{1.570796f, 1.570796f, 0.0f},
                          Fvector{0.065f, -0.01f, 0.02f}, 300, 400);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else if (kind == 5 && KA && KA->ID_Cycle_Safe("coop_medkit_0").valid())
    {
        coop_use_prop_set(0, item_visual, "bip01_l_hand", Fvector{-0.745615f, -0.425591f, 2.787933f}, Fvector{0.039369f, -0.032209f, -0.009368f}, 200, 200);
        coop_use_prop_set(1, "actors\\coop_props\\coop_syringe", "bip01_r_hand", Fvector{-1.416400f, 0.219085f, -1.832932f},
                          Fvector{0.039827f, 0.020829f, -0.001924f}, 730, 470);
    }
    else if (kind == 6 && KA && KA->ID_Cycle_Safe("coop_bandage_0").valid())
    {
        coop_use_prop_set(0, "actors\\coop_props\\coop_bandage_roll", "bip01_r_hand", Fvector{1.248723f, -1.000904f, -0.763223f},
                          Fvector{0.053294f, 0.037633f, -0.011083f}, 400, 400);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else if (kind == 10 && KA && KA->ID_Cycle_Safe("coop_pda_0").valid())
    {
        // the PDA open: held in the left hand at the chest, the right hand taps it
        coop_use_prop_set(0, item_visual, "bip01_l_hand", Fvector{-0.624045f, -0.689317f, -2.586547f}, Fvector{0.038624f, -0.041012f, -0.003839f}, 150, 0);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else if ((kind == 11 || kind == 12) && KA && KA->ID_Cycle_Safe(kind == 11 ? "coop_guitar_0" : "coop_harmonica_0").valid())
    {
        // an instrument: the NPCs' campfire playing (both arms), held as their prop section holds it
        LPCSTR prop = kind == 11 ? "guitar_a" : "harmonica_a";
        if (pSettings->section_exist(prop))
            coop_use_prop_set(0, item_visual ? item_visual : pSettings->r_string(prop, "visual"), pSettings->r_string(prop, "attach_bone_name"),
                              pSettings->r_fvector3(prop, "attach_angle_offset"), pSettings->r_fvector3(prop, "attach_position_offset"), 300, 0);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else if (kind == 9 && KA && KA->ID_Cycle_Safe("coop_canned_0").valid())
    {
        // canned food: the can in the left hand, a spoon in the right
        coop_use_prop_set(0, item_visual, "bip01_l_hand", Fvector{-2.058124f, 0.464096f, 2.806944f}, Fvector{0.036176f, 0.026438f, 0.044257f}, 350, 300);
        coop_use_prop_set(1, "equipments\\item_lozhka", "bip01_r_hand", Fvector{-1.867100f, -0.936969f, 0.485450f}, Fvector{0.020769f, 0.040142f, 0.006821f},
                          400, 350);
    }
    else if (kind == 8 && KA && KA->ID_Cycle_Safe("coop_repair_0").valid())
    {
        // a repair kit: the tool box in the left hand at the belt, the right hand works in it
        coop_use_prop_set(0, item_visual, "bip01_l_hand", Fvector{-2.414652f, -0.183390f, 1.912931f}, Fvector{0.034864f, -0.121700f, 0.018700f}, 450, 400);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else if (kind == 7 && KA && KA->ID_Cycle_Safe("coop_pills_0").valid())
    {
        coop_use_prop_set(0, item_visual, "bip01_l_hand", Fvector{-3.129748f, 0.462584f, -2.542320f}, Fvector{0.018839f, 0.006294f, 0.011473f}, 270, 270);
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    else
    {
        // the NPCs' campfire animations: the item's own NPC prop section ("<item>_a"), else: a drink is its own model
        // held like the vodka bottle (slid so its top sits where the bottle's does: a can is shorter); bread, sausage and
        // cigarettes use the kind's prop
        string128 own;
        xr_sprintf(own, "%s_a", section);
        auto prop_ok = [](LPCSTR c) { return c && pSettings->section_exist(c) && pSettings->line_exist(c, "visual") && pSettings->line_exist(c, "attach_bone_name"); };
        LPCSTR byk = kind == 2 ? "bread_a" : kind == 1 ? "kolbasa_a" : kind == 3 ? "sigaret" : nullptr;
        LPCSTR prop = prop_ok(own) ? (LPCSTR)own : nullptr, own_visual = nullptr;
        if (!prop && kind == 4 && item_visual && prop_ok("vodka_a"))
            prop = "vodka_a", own_visual = item_visual;
        if (!prop && prop_ok(byk))
            prop = byk;
        if (!prop && (kind == 5 || kind == 6 || kind == 7) && item_visual && prop_ok("vodka_a"))
            prop = "vodka_a", own_visual = item_visual;
        if (prop)
            coop_use_prop_set(0, own_visual ? own_visual : pSettings->r_string(prop, "visual"), pSettings->r_string(prop, "attach_bone_name"),
                              pSettings->r_fvector3(prop, "attach_angle_offset"), pSettings->r_fvector3(prop, "attach_position_offset"), 350, 300);
        else
            coop_use_prop_set(0, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
        if (kind == 4 && own_visual && m_coop_use_props[0].vis)
        {
            static float bottle_top = -1.f;
            if (bottle_top < 0.f)
            {
                IRenderVisual* V = ::Render->model_Create(pSettings->r_string("vodka_a", "visual"));
                bottle_top = V ? V->getVisData().box.max.y : 0.f;
                if (V)
                    ::Render->model_Delete(V);
            }
            const float shift = 0.5f * (bottle_top - m_coop_use_props[0].vis->getVisData().box.max.y);
            m_coop_use_props[0].ofs.c.mad(m_coop_use_props[0].ofs.j, shift);
        }
        coop_use_prop_set(1, nullptr, nullptr, Fvector{}, Fvector{}, 0, 0);
    }
    Msg("* COOP: player [%u] holds props [%s] [%s] (loaded %d %d, bones %d %d)", ID(), m_coop_use_props[0].key.size() ? m_coop_use_props[0].key.c_str() : "none",
        m_coop_use_props[1].key.size() ? m_coop_use_props[1].key.c_str() : "none", int(!!m_coop_use_props[0].vis), int(!!m_coop_use_props[1].vis),
        int(m_coop_use_props[0].bone == u16(-1) ? -1 : m_coop_use_props[0].bone), int(m_coop_use_props[1].bone == u16(-1) ? -1 : m_coop_use_props[1].bone));
    // a loop (the PDA, an instrument) lasts until "!stop" (or walking off); 10 min is only a watchdog if that never comes
    const u32 len = (kind >= 10 && kind <= 12) ? 600000 : kind == 13 ? 5000 : kind == 3 ? 7000 : kind == 7 ? 3000 : kind == 8 ? 5000 : kind == 9 ? 4000 : 3600;
    m_coop_use_pos = Position();
    m_coop_use_kind = kind;
    m_coop_use_start = Device.dwTimeGlobal;
    m_coop_use_end = Device.dwTimeGlobal + len;
    // -coop_dump_motions: once, every animation this player model has (to pick gestures from)
    static bool dumped = false;
    if (!dumped && strstr(Core.Params, "-coop_dump_motions"))
        if (IKinematicsAnimated* KA = smart_cast<IKinematicsAnimated*>(Visual()))
        {
            dumped = true;
            for (u16 sl = 0; sl < KA->LL_MotionsSlotCount(); ++sl)
            {
                shared_motions& sm = const_cast<shared_motions&>(KA->LL_MotionsSlot(sl));
                xr_string line;
                u32 n = 0;
                for (const auto& it : *sm.cycle())
                {
                    line += xr_string(it.first.c_str()) + " ";
                    if (++n % 25 == 0)
                    {
                        Msg("* COOP motions slot %u: %s", sl, line.c_str());
                        line.clear();
                    }
                }
                if (!line.empty())
                    Msg("* COOP motions slot %u: %s", sl, line.c_str());
            }
        }
    const bool has = smart_cast<IKinematicsAnimated*>(Visual()) && smart_cast<IKinematicsAnimated*>(Visual())->ID_Cycle_Safe(kind == 13 ? "coop_antirad_0" : kind == 12 ? "coop_harmonica_0" : kind == 11 ? "coop_guitar_0" : kind == 10 ? "coop_pda_0" : kind == 9 ? "coop_canned_0" : kind == 8 ? "coop_repair_0" : kind == 3 ? "coop_smoke_0" : kind == 7 ? "coop_pills_0" : kind == 6 ? "coop_bandage_0" : kind == 5 ? "coop_medkit_0" : kind == 4 ? "coop_drink_0" : kind == 2 ? "coop_bread_0" : kind == 1 ? "coop_eat_0" : "item_3_attack_0").valid();
    Msg("* COOP: player model torso part %u", u32(smart_cast<IKinematicsAnimated*>(Visual()) ? smart_cast<IKinematicsAnimated*>(Visual())->LL_PartID("torso") : BI_NONE));
    Msg("* COOP: player [%u] uses [%s]: item_%u on the upper body (%s)", ID(), section, u32(kind), has ? "found" : "MISSING on this model");
}

void CActor::g_SetAnimation(u32 mstate_rl)
{
    if (!g_Alive())
    {
        if (m_current_legs || m_current_torso)
        {
            SActorState* ST = 0;
            if (mstate_rl & mcCrouch)
                ST = &m_anims->m_crouch;
            else
                ST = &m_anims->m_normal;
            mstate_real = 0;
            m_current_legs.invalidate();
            m_current_torso.invalidate();

            smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(m_anims->m_dead_stop);
        }

        return;
    }
    STorsoWpn::eMovingState moving_idx = STorsoWpn::eIdle;
    SActorState* ST = 0;
    SAnimState* AS = 0;

    if (mstate_rl & mcCrouch)
        ST = &m_anims->m_crouch;
    else if (mstate_rl & mcClimb)
        ST = &m_anims->m_climb;
    else
        ST = &m_anims->m_normal;

    bool bAccelerated = isActorAccelerated(mstate_rl, IsZoomAimingMode());
    if (bAccelerated)
    {
        AS = &ST->m_run;
    }
    else
    {
        AS = &ST->m_walk;
    }
    if (mstate_rl & mcAnyMove)
    {
        if (bAccelerated)
            moving_idx = STorsoWpn::eRun;
        else
            moving_idx = STorsoWpn::eWalk;
    }
    // анимации
    MotionID M_legs;
    MotionID M_torso;
    MotionID M_head;

    //если мы просто стоим на месте
    bool is_standing = false;

    // Legs
    if (mstate_rl & mcLanding)
        M_legs = ST->landing[0];
    else if (mstate_rl & mcLanding2)
        M_legs = ST->landing[1];
    else if ((mstate_rl & mcTurn) && !(mstate_rl & mcClimb))
        M_legs = ST->legs_turn;
    else if (mstate_rl & mcFall)
        M_legs = ST->jump_idle;
    else if (mstate_rl & mcJump)
        M_legs = ST->jump_begin;
    else if (mstate_rl & mcFwd)
        M_legs = AS->legs_fwd;
    else if (mstate_rl & mcBack)
        M_legs = AS->legs_back;
    else if (mstate_rl & mcLStrafe)
        M_legs = AS->legs_ls;
    else if (mstate_rl & mcRStrafe)
        M_legs = AS->legs_rs;
    else
        is_standing = true;

    if (mstate_rl & mcSprint)
    {
        g_SetSprintAnimation(mstate_rl, M_head, M_torso, M_legs);
        moving_idx = STorsoWpn::eSprint;
    }
    //---------------------------------------------------------------
    if (this == Level().CurrentViewEntity())
        if (((mstate_rl & mcSprint) != (mstate_old & mcSprint)) || ((mstate_rl & mcAnyMove) != (mstate_old & mcAnyMove)) || ((mstate_rl & mcCrouch) != (mstate_old & mcCrouch)) ||
            ((mstate_rl & mcAccel) != (mstate_old & mcAccel)))
            g_player_hud->OnMovementChanged(static_cast<ACTOR_DEFS::EMoveCommand>(mstate_rl));
    //-----------------------------------------------------------------------
    // Torso
    if (mstate_rl & mcClimb)
    {
        if (mstate_rl & mcFwd)
            M_torso = AS->legs_fwd;
        else if (mstate_rl & mcBack)
            M_torso = AS->legs_back;
        else if (mstate_rl & mcLStrafe)
            M_torso = AS->legs_ls;
        else if (mstate_rl & mcRStrafe)
            M_torso = AS->legs_rs;
    }

    if (!M_torso)
    {
        CInventoryItem* _i = inventory().ActiveItem();
        CHudItem* H = smart_cast<CHudItem*>(_i);
        CWeapon* W = smart_cast<CWeapon*>(_i);
        CMissile* M = smart_cast<CMissile*>(_i);
        CArtefact* A = smart_cast<CArtefact*>(_i);

        if (_i)
        {
            if (H)
            {
                VERIFY(H->animation_slot() <= _total_anim_slots_);
                u32 anim_slot = H->animation_slot();
                // COOP: Gunslinger puts SMGs on slot 8 and pump shotguns on slot 9 for its first-person hands; the
                // body model has no proper aimed/firing poses there (another player looked hip-firing / sideways), so
                // another player's body uses the rifle poses for them
                if (this != Actor() && W && (anim_slot == 8 || anim_slot == 9))
                    anim_slot = 2;
                STorsoWpn* TW = &ST->m_torso[anim_slot - 1];
                if (!b_DropActivated && !fis_zero(f_DropPower))
                {
                    M_torso = TW->drop;
                    if (!M_torso)
                    {
                        Msg("! drop animation for %s", *(H->object().cName()));
                        M_torso = ST->m_torso_idle;
                    };
                    m_bAnimTorsoPlayed = TRUE;
                }
                else
                {
                    if (!m_bAnimTorsoPlayed)
                    {
                        if (W)
                        {
                            bool K = inventory().GetActiveSlot() == KNIFE_SLOT;
                            bool R3 = W->IsTriStateReload();
                            // COOP: another player's weapon is aimed on its machine (cgZoom), not here
                            const bool aimed = W->IsZoomed() || (this != Actor() && W->m_coop_remote_zoom);

                            if (K)
                            {
                                switch (W->GetState())
                                {
                                case CWeapon::eIdle: M_torso = TW->moving[moving_idx]; break;

                                case CWeapon::eFire:
                                    if (is_standing)
                                        M_torso = M_legs = M_head = TW->all_attack_0;
                                    else
                                        M_torso = TW->attack_zoom;
                                    break;

                                case CWeapon::eFire2:
                                    if (is_standing)
                                        M_torso = M_legs = M_head = TW->all_attack_1;
                                    else
                                        M_torso = TW->fire_idle;
                                    break;

                                case CWeapon::eReload: M_torso = TW->reload; break;
                                case CWeapon::eShowing: M_torso = TW->draw; break;
                                case CWeapon::eHiding: M_torso = TW->holster; break;
                                default: M_torso = TW->moving[moving_idx]; break;
                                }
                            }
                            else
                            {
                                switch (W->GetState())
                                {
                                case CWeapon::eIdle: M_torso = aimed ? TW->zoom : TW->moving[moving_idx]; break;
                                case CWeapon::eFire: M_torso = aimed ? TW->attack_zoom : TW->attack; break;
                                case CWeapon::eFire2: M_torso = aimed ? TW->attack_zoom : TW->attack; break;
                                case CWeapon::eReload:
                                    if (!R3)
                                        M_torso = TW->reload;
                                    else
                                    {
                                        CWeapon::EWeaponSubStates sub_st = W->GetReloadState();
                                        switch (sub_st)
                                        {
                                        case CWeapon::eSubstateReloadBegin: M_torso = TW->reload; break;
                                        case CWeapon::eSubstateReloadInProcess: M_torso = TW->reload_1; break;
                                        case CWeapon::eSubstateReloadEnd: M_torso = TW->reload_2; break;
                                        default: M_torso = TW->reload; break;
                                        }
                                    }
                                    break;

                                case CWeapon::eShowing: M_torso = TW->draw; break;
                                case CWeapon::eHiding: M_torso = TW->holster; break;
                                default: M_torso = TW->moving[moving_idx]; break;
                                }
                            }
                        }
                        else if (M)
                        {
                            if (is_standing)
                            {
                                switch (M->GetState())
                                {
                                case CMissile::eShowing: M_torso = TW->draw; break;
                                case CMissile::eHiding: M_torso = TW->holster; break;
                                case CMissile::eIdle: M_torso = TW->moving[moving_idx]; break;
                                case CMissile::eThrowStart: M_torso = M_legs = M_head = TW->all_attack_0; break;
                                case CMissile::eReady: M_torso = M_legs = M_head = TW->all_attack_1; break;
                                case CMissile::eThrow: M_torso = M_legs = M_head = TW->all_attack_2; break;
                                case CMissile::eThrowEnd: M_torso = M_legs = M_head = TW->all_attack_2; break;
                                default: M_torso = TW->draw; break;
                                }
                            }
                            else
                            {
                                switch (M->GetState())
                                {
                                case CMissile::eShowing: M_torso = TW->draw; break;
                                case CMissile::eHiding: M_torso = TW->holster; break;
                                case CMissile::eIdle: M_torso = TW->moving[moving_idx]; break;
                                case CMissile::eThrowStart: M_torso = TW->attack_zoom; break;
                                case CMissile::eReady: M_torso = TW->fire_idle; break;
                                case CMissile::eThrow: M_torso = TW->fire_end; break;
                                case CMissile::eThrowEnd: M_torso = TW->fire_end; break;
                                default: M_torso = TW->draw; break;
                                }
                            }
                        }
                        else if (A)
                        {
                            switch (A->GetState())
                            {
                            case CArtefact::eIdle: M_torso = TW->moving[moving_idx]; break;
                            case CArtefact::eShowing: M_torso = TW->draw; break;
                            case CArtefact::eHiding: M_torso = TW->holster; break;
                            case CArtefact::eActivating: M_torso = TW->zoom; break;
                            default: M_torso = TW->moving[moving_idx];
                            }
                        }
                    }
                }
            }
        }
        else
        {
            STorsoWpn* TW = &ST->m_torso[13];
            if (!m_bAnimTorsoPlayed)
                M_torso = TW->moving[moving_idx];
        }
    }

    if (!M_legs)
    {
        if ((mstate_rl & mcCrouch) && !isActorAccelerated(mstate_rl, IsZoomAimingMode())) //!(mstate_rl&mcAccel))
        {
            M_legs = smart_cast<IKinematicsAnimated*>(Visual())->ID_Cycle("cr_idle_1");
        }
        else
            M_legs = ST->legs_idle;
    }
    if (!M_head)
        M_head = ST->m_head_idle;
    if (!M_torso)
    {
        if (m_bAnimTorsoPlayed)
            M_torso = m_current_torso;
        else
            M_torso = ST->m_torso_idle;
    }

    // COOP: another player using an item - the NPCs' campfire item animation (item_N: take out, use, put away) on the
    // UPPER BODY only (those are sitting animations: the legs keep standing / walking)
    bool coop_use_torso_part = false;
    // an instrument loop ends when that player walks off (GA's script stops the music then; drawing a weapon gives the
    // instrument back, which sends "!stop")
    if (this != Actor() && m_coop_use_end && (m_coop_use_kind == 11 || m_coop_use_kind == 12) && Position().distance_to_xz(m_coop_use_pos) > 0.5f)
        m_coop_use_end = Device.dwTimeGlobal;
    if (this != Actor() && m_coop_use_end && Device.dwTimeGlobal < m_coop_use_end)
    {
        const u32 t = Device.dwTimeGlobal - m_coop_use_start, total = m_coop_use_end - m_coop_use_start;
        LPCSTR stage = t < 700 ? "draw_0" : (t + 700 < total ? "attack_0" : (m_coop_use_kind == 3 ? "drop_0" : "holster_0"));
        string64 nm;
        // co-op's own standing animations (meshesctors\coop_use_animation.omf): a medkit jab to the neck, a bandage
        // wrapped round the forearm. Older stand-ins if that file is missing.
        IKinematicsAnimated* KA_ = smart_cast<IKinematicsAnimated*>(Visual());
        // standing drink / eat (the campfire arm motion, the left hand on the hip or holding the food)
        static const char* own_anim[] = {nullptr, "coop_eat_0", "coop_bread_0", "coop_smoke_0", "coop_drink_0", "coop_medkit_0", "coop_bandage_0", "coop_pills_0", "coop_repair_0", "coop_canned_0", "coop_pda_0", "coop_guitar_0", "coop_harmonica_0", "coop_antirad_0"};
        MotionID mid = m_coop_use_kind < 14 && own_anim[m_coop_use_kind] ? KA_->ID_Cycle_Safe(own_anim[m_coop_use_kind]) : MotionID();
        if (!mid.valid())
        {
            if (m_coop_use_kind == 6) // a bandage: both hands wrap it (the scientists' hand wash)
                xr_strcpy(nm, "sci_wash_hands_0");
            else
                xr_sprintf(nm, "item_%u_%s", u32(m_coop_use_kind), stage);
            mid = KA_->ID_Cycle_Safe(nm);
        }
        if (mid.valid())
            M_torso = mid, coop_use_torso_part = true;
    }
    else if (m_coop_use_end && Device.dwTimeGlobal >= m_coop_use_end)
        m_coop_use_end = 0;

    // есть анимация для всего - запустим / иначе запустим анимацию по частям
    if (m_current_torso != M_torso)
    {
        static const bool coop_trace = !!strstr(Core.Params, "-coop_trace");
        if (coop_trace && this != Actor())
        {
            CWeapon* TW_ = smart_cast<CWeapon*>(inventory().ActiveItem());
            const auto nm = smart_cast<IKinematicsAnimated*>(Visual())->LL_MotionDefName_dbg(M_torso);
            Msg("* COOP: remote torso [%u] -> [%s] item [%s] state %d zoom %d torso yaw %.2f pitch %.2f model yaw %.2f+%.2f", ID(), nm.first ? nm.first : "?",
                inventory().ActiveItem() ? inventory().ActiveItem()->object().cNameSect().c_str() : "none", TW_ ? int(TW_->GetState()) : -1,
                TW_ ? int(TW_->m_coop_remote_zoom) : -1, r_torso.yaw, r_torso.pitch, r_model_yaw, r_model_yaw_delta);
        }
        static u16 torso_part = BI_NONE;
        if (coop_use_torso_part && torso_part == BI_NONE)
            torso_part = smart_cast<IKinematicsAnimated*>(Visual())->LL_PartID("torso");
        if (coop_use_torso_part && torso_part != BI_NONE)
            m_current_torso_blend = smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(torso_part, M_torso);
        else if (m_bAnimTorsoPlayed)
            m_current_torso_blend = smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(M_torso, TRUE, AnimTorsoPlayCallBack, this);
        else /**/
            m_current_torso_blend = /**/ smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(M_torso);

        m_current_torso = M_torso;
    }
    if (m_current_head != M_head)
    {
        if (M_head)
            smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(M_head);
        m_current_head = M_head;
    }
    if (m_current_legs != M_legs)
    {
        float pos = 0.f;
        VERIFY(!m_current_legs_blend || !fis_zero(m_current_legs_blend->timeTotal));
        if ((mstate_real & mcAnyMove) && (mstate_old & mcAnyMove) && m_current_legs_blend)
            pos = fmod(m_current_legs_blend->timeCurrent, m_current_legs_blend->timeTotal) / m_current_legs_blend->timeTotal;
        m_current_legs_blend = smart_cast<IKinematicsAnimated*>(Visual())->PlayCycle(M_legs, TRUE, legs_play_callback, this);
        if ((!(mstate_old & mcAnyMove)) && (mstate_real & mcAnyMove))
            pos = 0.5f * Random.randI(2);
        if (m_current_legs_blend)
            m_current_legs_blend->timeCurrent = m_current_legs_blend->timeTotal * pos;
        m_current_legs = M_legs;

        CStepManager::on_animation_start(M_legs, m_current_legs_blend);
    }

#ifdef DEBUG
    if (bDebug)
    {
        HUD().Font().pFontStat->OutSetI(0, 0);
        HUD().Font().pFontStat->OutNext("[%s]", mov_state[moving_idx]);
    }
#endif

#ifdef DEBUG
    if ((Level().CurrentControlEntity() == this) && g_ShowAnimationInfo)
    {
        string128 buf;
        strcpy(buf, "");
        if (isActorAccelerated(mstate_rl, IsZoomAimingMode()))
            strcat(buf, "Accel ");
        if (mstate_rl & mcCrouch)
            strcat(buf, "Crouch ");
        if (mstate_rl & mcFwd)
            strcat(buf, "Fwd ");
        if (mstate_rl & mcBack)
            strcat(buf, "Back ");
        if (mstate_rl & mcLStrafe)
            strcat(buf, "LStrafe ");
        if (mstate_rl & mcRStrafe)
            strcat(buf, "RStrafe ");
        if (mstate_rl & mcJump)
            strcat(buf, "Jump ");
        if (mstate_rl & mcFall)
            strcat(buf, "Fall ");
        if (mstate_rl & mcTurn)
            strcat(buf, "Turn ");
        if (mstate_rl & mcLanding)
            strcat(buf, "Landing ");
        if (mstate_rl & mcLLookout)
            strcat(buf, "LLookout ");
        if (mstate_rl & mcRLookout)
            strcat(buf, "RLookout ");
        if (m_bJumpKeyPressed)
            strcat(buf, "+Jumping ");
        HUD().Font().pFontStat->OutNext("MSTATE:     [%s]", buf);
    };
#endif

    if (!m_current_torso_blend)
        return;

    IKinematicsAnimated* skeleton_animated = smart_cast<IKinematicsAnimated*>(Visual());

    CMotionDef* motion0 = skeleton_animated->LL_GetMotionDef(m_current_torso);
    VERIFY(motion0);
    if (!(motion0->flags & esmSyncPart))
        return;

    if (!m_current_legs_blend)
        return;

    CMotionDef* motion1 = skeleton_animated->LL_GetMotionDef(m_current_legs);
    VERIFY(motion1);
    if (!(motion1->flags & esmSyncPart))
        return;

    m_current_torso_blend->timeCurrent = m_current_legs_blend->timeCurrent / m_current_legs_blend->timeTotal * m_current_torso_blend->timeTotal;
}

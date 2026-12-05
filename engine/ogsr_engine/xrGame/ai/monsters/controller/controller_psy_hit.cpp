#include "stdafx.h"
#include "controller_psy_hit.h"
#include "../BaseMonster/base_monster.h"
#include "controller.h"
#include "../control_animation_base.h"
#include "../control_direction_base.h"
#include "../control_movement_base.h"
#include "../../../level.h"
#include "../../../actor.h"
#include "../../../ActorEffector.h"
#include "../../../../xr_3da/CameraBase.h"
#include "../../../CharacterPhysicsSupport.h"
#include "../../../level_debug.h"
#include "../../../ActorCondition.h"
#include "../../../HudManager.h"
#include "../../../inventory.h"
#include "../../../coop_trade.h"

CActor* CControllerPsyHit::target() const { return m_target_id == 0xffff ? nullptr : smart_cast<CActor*>(Level().Objects.net_Find(m_target_id)); }
bool CControllerPsyHit::target_local() const { return target() && target() == Actor(); }

void CControllerPsyHit::load(LPCSTR section)
{
    m_min_tube_dist = READ_IF_EXISTS(pSettings, r_float, section, "tube_condition_min_distance", 10.f);
    m_disable_camera_effect = !!READ_IF_EXISTS(pSettings, r_bool, section, "tube_disable_camera_effect", false);
    m_disable_actor_block = !!READ_IF_EXISTS(pSettings, r_bool, section, "tube_disable_actor_block", false);
}

void CControllerPsyHit::reinit()
{
    inherited::reinit();

    IKinematicsAnimated* skel = smart_cast<IKinematicsAnimated*>(m_object->Visual());
    m_stage[0] = skel->ID_Cycle_Safe("psy_attack_0");
    VERIFY(m_stage[0]);
    m_stage[1] = skel->ID_Cycle_Safe("psy_attack_1");
    VERIFY(m_stage[1]);
    m_stage[2] = skel->ID_Cycle_Safe("psy_attack_2");
    VERIFY(m_stage[2]);
    m_stage[3] = skel->ID_Cycle_Safe("psy_attack_3");
    VERIFY(m_stage[3]);
    m_current_index = 0;

    m_time_last_tube = 0;
    m_sound_state = eNone;
}

bool CControllerPsyHit::tube_ready() const
{
    u32 tube_condition_min_delay = 5000;
    if (CController* controller = smart_cast<CController*>(m_object))
        tube_condition_min_delay = controller->m_tube_condition_min_delay;

    return m_time_last_tube + tube_condition_min_delay < time();
}

bool CControllerPsyHit::check_start_conditions()
{
    if (is_active())
        return false;

    if (m_man->is_captured_pure())
        return false;

    const CActor* enemy = smart_cast<const CActor*>(m_object->EnemyMan.get_enemy());
    if (!enemy)
        return false;
    m_target_id = enemy->ID();

    if (enemy == Actor() && Actor()->Cameras().GetCamEffector(eCEControllerPsyHit))
        return false;

    if (!see_enemy())
        return false;

    if (!tube_ready())
        return false;

    if (m_object->Position().distance_to(enemy->Position()) < m_min_tube_dist)
        return false;

    return true;
}

void CControllerPsyHit::activate()
{
    m_man->capture_pure(this);
    m_man->subscribe(this, ControlCom::eventAnimationEnd);

    m_man->path_stop(this);
    m_man->move_stop(this);

    //////////////////////////////////////////////////////////////////////////
    // set direction
    SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
    VERIFY(ctrl_dir);
    ctrl_dir->heading.target_speed = 3.f;
    if (target())
        ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(target()->Position());

    //////////////////////////////////////////////////////////////////////////
    m_current_index = 0;
    play_anim();

    m_blocked = false;

    set_sound_state(ePrepare);
}

void CControllerPsyHit::deactivate()
{
    m_man->release_pure(this);
    m_man->unsubscribe(this, ControlCom::eventAnimationEnd);

    if (m_blocked && target_local())
        Actor()->inventory().SetSlotsBlocked(INV_STATE_BLOCK_ALL, false);

    set_sound_state(eNone);
}

void CControllerPsyHit::on_event(ControlCom::EEventType type, ControlCom::IEventData* data)
{
    if (type == ControlCom::eventAnimationEnd)
    {
        if (m_current_index < 3)
        {
            m_current_index++;
            play_anim();

            switch (m_current_index)
            {
            case 1: death_glide_start(); break;
            case 2: hit(); break;
            case 3: death_glide_end(); break;
            }
        }
        else
        {
            m_man->deactivate(this);
            return;
        }
    }
}

void CControllerPsyHit::play_anim()
{
    SControlAnimationData* ctrl_anim = (SControlAnimationData*)m_man->data(this, ControlCom::eControlAnimation);
    VERIFY(ctrl_anim);

    ctrl_anim->global.set_motion(m_stage[m_current_index]);
    ctrl_anim->global.actual = false;
}

namespace detail
{

bool check_actor_visibility(const Fvector trace_from, const Fvector trace_to, CObject* object)
{
    const float dist = trace_from.distance_to(trace_to);
    Fvector trace_dir;
    trace_dir.sub(trace_to, trace_from);

    // DBG().level_info(this).add_item	(trace_from,trace_to,D3DCOLOR_XRGB(0,150,150));

    collide::rq_result l_rq;
    l_rq.O = NULL;
    Level().ObjectSpace.RayPick(trace_from, trace_dir, dist, collide::rqtBoth, l_rq, object);

    return l_rq.O == Actor() || (l_rq.range >= dist - 0.1f);
}

} // namespace detail

bool CControllerPsyHit::see_enemy() { return target() && m_object->EnemyMan.see_enemy_now(target()); }

bool CControllerPsyHit::check_conditions_final()
{
    if (!m_object->g_Alive())
        return false;

    CActor* A = target();
    if (!A)
        return false;

    if (!m_object->EnemyMan.is_enemy(A))
        return false;

    if (!A->g_Alive())
        return false;

    if (m_object->Position().distance_to_xz(A->Position()) < m_min_tube_dist - 2)
        return false;

    return see_enemy();
}

void CControllerPsyHit::death_glide_start()
{
    if (!check_conditions_final())
    {
        m_man->deactivate(this);
        return;
    }

    const float glide_time = m_man->animation().motion_time(m_stage[1], m_object->Visual());
    if (!target_local())
    {
        // COOP: the guest's machine plays the glide on its player
        coop_monster_fx(m_object, target(), mfxTubeStart, glide_time, m_disable_actor_block ? 0.f : 1.f);
        smart_cast<CController*>(m_object)->draw_fire_particles();
        set_sound_state(eStart);
    }
    else
    {
        if (!m_disable_actor_block)
            if (CController* controller = smart_cast<CController*>(m_object))
            {
                controller->CControlledActor::install();
                controller->CControlledActor::dont_need_turn();
            }
        fx_glide_start(glide_time, !m_disable_actor_block);
        if (!m_disable_camera_effect)
            smart_cast<CController*>(m_object)->draw_fire_particles();
        set_sound_state(eStart);
        m_blocked = !m_disable_actor_block;
    }

    //////////////////////////////////////////////////////////////////////////
    // set direction
    SControlDirectionData* ctrl_dir = (SControlDirectionData*)m_man->data(this, ControlCom::eControlDir);
    VERIFY(ctrl_dir);
    ctrl_dir->heading.target_speed = 3.f;
    ctrl_dir->heading.target_angle = m_man->direction().angle_to_target(target()->Position());
}

// the glide's effects on the local player (the host's when it is the target; on a guest's machine, the guest's)
void CControllerPsyHit::fx_glide_start(float glide_time, bool block)
{
    if (block)
        HUD().GetUI()->HideGameIndicators();

    if (!m_disable_camera_effect)
    {
        // Start effector
        VERIFY(!Actor()->Cameras().GetCamEffector(eCEControllerPsyHit));

        Fvector src_pos = Actor()->cam_Active()->vPosition;
        Fvector target_pos = m_object->Position();
        target_pos.y += 1.2f;

        Fvector dir;
        dir.sub(target_pos, src_pos);

        float dist = dir.magnitude();
        dir.normalize();

        float const actor_psy_immunity = Actor()->conditions().GetHitImmunity(ALife::eHitTypeTelepatic);

        target_pos.mad(src_pos, dir, 0.01f + actor_psy_immunity * (dist - 4.8f));

        float const base_fov = g_fov;
        float const dest_fov = g_fov - (g_fov - 10.f) * actor_psy_immunity;

        Actor()->Cameras().AddCamEffector(xr_new<CControllerPsyHitCamEffector>(eCEControllerPsyHit, src_pos, target_pos, glide_time, base_fov, dest_fov));

        dir.sub(src_pos, target_pos);
        dir.normalize();
        float h, p;
        dir.getHP(h, p);
        dir.setHP(h, p + PI_DIV_3);
        Actor()->character_physics_support()->movement()->ApplyImpulse(dir, Actor()->GetMass() * 530.f);
    }

    if (block)
        Actor()->inventory().SetSlotsBlocked(INV_STATE_BLOCK_ALL, true);
}

void CControllerPsyHit::death_glide_end()
{
    CController* monster = smart_cast<CController*>(m_object);
    monster->draw_fire_particles();

    if (target_local())
    {
        monster->m_sound_tube_hit_left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
        monster->m_sound_tube_hit_right.play_at_pos(Actor(), Fvector().set(1.f, 0.f, 1.f), sm_2D);
    }

    if (target())
        m_object->Hit_Psy(target(), monster->m_tube_damage);

    m_time_last_tube = Device.dwTimeGlobal;
    stop();
}

void CControllerPsyHit::update_frame()
{
    // if (m_sound_state == eStart) {
    //	CController *monster = smart_cast<CController *>(m_object);
    //	if (!monster->m_sound_tube_start._feedback()) {
    //		m_sound_state = ePull;
    //		monster->m_sound_tube_pull.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
    //	}
    // }
}

void CControllerPsyHit::set_sound_state(ESoundState state)
{
    CController* monster = smart_cast<CController*>(m_object);
    // COOP: the tube's 2D sounds are its target's (on the host: only when the host is the target)
    const bool here = !Level().Server || target_local();
    if (state == ePrepare)
    {
        if (here)
            monster->m_sound_tube_prepare.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
        else
            coop_monster_fx(m_object, target(), mfxTubePrepare);
    }
    else if (state == eStart)
    {
        if (monster->m_sound_tube_prepare._feedback())
            monster->m_sound_tube_prepare.stop();

        if (here)
        {
            monster->m_sound_tube_start.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
            monster->m_sound_tube_pull.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
        }
    }
    else if (state == eHit)
    {
        if (monster->m_sound_tube_start._feedback())
            monster->m_sound_tube_start.stop();
        if (monster->m_sound_tube_pull._feedback())
            monster->m_sound_tube_pull.stop();

        // monster->m_sound_tube_hit_left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
        // monster->m_sound_tube_hit_right.play_at_pos(Actor(), Fvector().set(1.f, 0.f, 1.f), sm_2D);
    }
    else if (state == eNone)
    {
        if (monster->m_sound_tube_start._feedback())
            monster->m_sound_tube_start.stop();
        if (monster->m_sound_tube_pull._feedback())
            monster->m_sound_tube_pull.stop();
        if (monster->m_sound_tube_prepare._feedback())
            monster->m_sound_tube_prepare.stop();
    }

    m_sound_state = state;
}

void CControllerPsyHit::hit()
{
    // CController *monster	= smart_cast<CController *>(m_object);

    set_sound_state(eHit);
    // m_object->Hit_Psy		(Actor(), monster->m_tube_damage);
}

void CControllerPsyHit::stop()
{
    if (CController* controller = smart_cast<CController*>(m_object))
        if (controller->CControlledActor::is_controlling())
            controller->CControlledActor::release();

    if (target_local())
        fx_glide_end();
    else
        coop_monster_fx(m_object, target(), mfxTubeEnd, m_blocked ? 1.f : 0.f);
}

void CControllerPsyHit::fx_glide_end()
{
    HUD().GetUI()->ShowGameIndicators();

    // Stop camera effector
    CEffectorCam* ce = Actor()->Cameras().GetCamEffector(eCEControllerPsyHit);
    if (ce)
        Actor()->Cameras().RemoveCamEffector(eCEControllerPsyHit);
}

// COOP guest: the host aims this controller's tube at our player
void CControllerPsyHit::coop_fx(u8 kind, float v, float v2)
{
    CController* monster = smart_cast<CController*>(m_object);
    if (!Actor() || !monster)
        return;
    switch (kind)
    {
    case mfxTubePrepare: monster->m_sound_tube_prepare.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D); break;
    case mfxTubeStart:
        if (monster->m_sound_tube_prepare._feedback())
            monster->m_sound_tube_prepare.stop();
        monster->m_sound_tube_start.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
        monster->m_sound_tube_pull.play_at_pos(Actor(), Fvector().set(0.f, 0.f, 0.f), sm_2D);
        if (!Actor()->Cameras().GetCamEffector(eCEControllerPsyHit))
            fx_glide_start(v, v2 > 0.5f);
        break;
    case mfxTubeEnd:
        if (monster->m_sound_tube_start._feedback())
            monster->m_sound_tube_start.stop();
        if (monster->m_sound_tube_pull._feedback())
            monster->m_sound_tube_pull.stop();
        monster->m_sound_tube_hit_left.play_at_pos(Actor(), Fvector().set(-1.f, 0.f, 1.f), sm_2D);
        monster->m_sound_tube_hit_right.play_at_pos(Actor(), Fvector().set(1.f, 0.f, 1.f), sm_2D);
        fx_glide_end();
        Actor()->inventory().SetSlotsBlocked(INV_STATE_BLOCK_ALL, false);
        break;
    }
}

void CControllerPsyHit::on_death()
{
    if (!is_active())
        return;

    stop();

    m_man->deactivate(this);
}

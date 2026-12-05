#pragma once
#include "../control_combase.h"
#include "../../../../Include\xrRender\Kinematics.h"
#include "../../../../xr_3da/bone.h"

class CActor;

class CControllerPsyHit : public CControl_ComCustom<>
{
    typedef CControl_ComCustom<> inherited;

    MotionID m_stage[4];
    u8 m_current_index{};

    enum ESoundState
    {
        ePrepare,
        eStart,
        ePull,
        eHit,
        eNone
    } m_sound_state{};

    float m_min_tube_dist{};
    bool m_disable_camera_effect{};
    bool m_disable_actor_block{};

    // internal flag if weapon was hidden
    bool m_blocked{};

    u32 m_time_last_tube{};

    u16 m_target_id{0xffff}; // COOP: the player this tube is aimed at (the host's or a guest's)
    CActor* target() const;
    bool target_local() const; // the host's own player: effects play here

public:
    virtual void load(LPCSTR section);
    virtual void reinit();
    virtual void update_frame();
    virtual bool check_start_conditions();
    virtual void activate();
    virtual void deactivate();

    virtual void on_event(ControlCom::EEventType, ControlCom::IEventData*);

    void on_death();
    bool tube_ready() const;

    // COOP guest: the tube's effects on our own player (the host aims it at us)
    void coop_fx(u8 kind, float v, float v2);

private:
    void stop();

    void play_anim();
    void death_glide_start();
    void death_glide_end();
    void fx_glide_start(float glide_time, bool block); // effects on the local player (Actor())
    void fx_glide_end();

    void set_sound_state(ESoundState state);
    void hit();
    bool check_conditions_final();
    bool see_enemy();
};

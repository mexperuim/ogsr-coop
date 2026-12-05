#pragma once

#include "control_combase.h"
#include "../../../xr_3da/SkeletonMotions.h"
#include "../../../Include\xrRender\Kinematics.h"
#include "../../../Include\xrRender\KinematicsAnimated.h"
#include "../../../Include\xrRender\animation_motion.h"
#include "../../../Include\xrRender\animation_blend.h"

struct SAnimationPart
{
    CBlend* blend;
    bool actual;
    u32 time_started;

    void init()
    {
        motion.invalidate();
        blend = 0;
        actual = true;
        time_started = 0;
    }

    void set_motion(MotionID const& m);
    MotionID const& get_motion() const { return motion; }

private:
    MotionID motion;
};

struct SControlAnimationData : public ControlCom::IComData
{
    float _speed;
    IC void set_speed(float v)
    {
        _speed = v;
        VERIFY2(_abs(_speed) < 1000, "SControlAnimationData::set_speed too big");
    };
    IC float get_speed() { return _speed; };
    SAnimationPart global;
    SAnimationPart legs;
    SAnimationPart torso;
};

struct SAnimationSignalEventData : public ControlCom::IEventData
{
    MotionID motion;
    float time_perc;
    u32 event_id;
    IC SAnimationSignalEventData(MotionID m, float perc, u32 id) : time_perc(perc), event_id(id), motion(m) {}
};

class CControlAnimation : public CControl_ComPure<SControlAnimationData>
{
    typedef CControl_ComPure<SControlAnimationData> inherited;

    IKinematicsAnimated* m_skeleton_animated{};

    // animation events
    struct SAnimationEvent
    {
        float time_perc;
        u32 event_id;
        bool handled;
    };

    using ANIMATION_EVENT_VEC = xr_vector<SAnimationEvent>;
    using ANIMATION_EVENT_MAP = xr_map<MotionID, ANIMATION_EVENT_VEC>;
    ANIMATION_EVENT_MAP m_anim_events;

    bool m_freeze{};
    float m_saved_global_speed{};
    float m_saved_legs_speed{};
    float m_saved_torso_speed{};

public:
    bool m_global_animation_end;
    bool m_legs_animation_end;
    bool m_torso_animation_end;

public:
    virtual void reinit();
    virtual void update_frame();
    virtual void reset_data();

    void add_anim_event(MotionID, float, u32);

    CBlend* current_blend() { return m_data.global.blend; }

    void restart();

    void freeze();
    void unfreeze();

    // Services
    IC float motion_time(MotionID motion_id, IRenderVisual* visual);

    // COOP: monsters think on the host only. The host reports what it plays (global/legs/torso + global speed, and the
    // blends so a replay of the same attack counts); a guest's copy plays exactly that instead of its own choice.
    void coop_get(MotionID ids[3], CBlend* blends[3], float& speed) const
    {
        ids[0] = m_data.global.get_motion();
        ids[1] = m_data.legs.get_motion();
        ids[2] = m_data.torso.get_motion();
        blends[0] = m_data.global.blend;
        blends[1] = m_data.legs.blend;
        blends[2] = m_data.torso.blend;
        speed = m_data.global.blend ? m_data.global.blend->speed : -1.f;
    }
    bool m_coop_remote = false;
    MotionID m_coop_ids[3];
    float m_coop_speed = -1.f;
    u8 m_coop_seq = 0, m_coop_seq_played = 0;
    void coop_update_remote();

private:
    void play();
    void play_part(SAnimationPart& part, PlayCallback callback);
    void check_events(SAnimationPart& part);
    void check_callbacks();

    void restart(SAnimationPart& part, PlayCallback callback);

public:
    enum EAnimationEventType
    {
        eAnimationHit = u32(0),
        eAnimationCustom
    };
};

// get motion time, when just MotionID available
IC float CControlAnimation::motion_time(MotionID motion_id, IRenderVisual* visual)
{
    IKinematicsAnimated* skeleton_animated = smart_cast<IKinematicsAnimated*>(visual);
    VERIFY(skeleton_animated);
    CMotionDef* motion_def = skeleton_animated->LL_GetMotionDef(motion_id);
    VERIFY(motion_def);
    CMotion* motion = skeleton_animated->LL_GetRootMotion(motion_id);
    VERIFY(motion);
    return (motion->GetLength() / motion_def->Speed());
}

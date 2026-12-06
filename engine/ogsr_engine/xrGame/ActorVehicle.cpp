#include "stdafx.h"
#include "../xr_3da/NET_Server_Trash/NET_ENet.h"
#include "coop_trade.h"

#include "actor.h"
#include "../xr_3da/camerabase.h"

#include "ActorEffector.h"
#include "holder_custom.h"
#ifdef DEBUG
#include "PHDebug.h"
#endif
#include "alife_space.h"
#include "hit.h"
#include "PHDestroyable.h"
#include "Car.h"
#include "..\Include/xrRender/Kinematics.h"
#include "..\Include/xrRender/KinematicsAnimated.h"
#include "PHShellSplitter.h"

#include "actor_anim_defs.h"
#include "game_object_space.h"
#include "characterphysicssupport.h"
#include "inventory.h"
#include "Weapon.h"

#include "script_callback_ex.h"
#include "script_game_object.h"

void CActor::attach_Vehicle(CHolderCustom* vehicle)
{
    if (!vehicle)
        return;

    if (m_holder)
        return;
    PickupModeOff();
    m_holder = vehicle;

    IKinematicsAnimated* V = smart_cast<IKinematicsAnimated*>(Visual());
    R_ASSERT(V);

    if (!m_holder->attach_Actor(this))
    {
        m_holder = NULL;
        return;
    }
    // temp play animation
    CCar* car = smart_cast<CCar*>(m_holder);
    u16 anim_type = car->DriverAnimationType();
    SVehicleAnimCollection& anims = m_vehicle_anims->m_vehicles_type_collections[anim_type];
    V->PlayCycle(anims.idles[0], FALSE);

    ResetCallbacks();
    u16 head_bone = V->dcast_PKinematics()->LL_BoneID("bip01_head");
    V->dcast_PKinematics()->LL_GetBoneInstance(u16(head_bone)).set_callback(bctPhysics, VehicleHeadCallback, this);

    character_physics_support()->movement()->DestroyCharacter();
    mstate_wishful = 0;
    m_holderID = car->ID();

    SetWeaponHideState(INV_STATE_CAR, true);

    CStepManager::on_animation_start(MotionID(), 0);

    this->callback(GameObject::eAttachVehicle)(car->lua_game_object());
    if (xrnet_is_guest() && this == Actor())
        coop_send_ride(car->ID(), Position()); // COOP: the host sits our character in the passenger seat
    else if (this == Actor())
        coop_host_ride(car->ID(), !car->coop_host_passenger()); // COOP: guests see the host's player seated
}

void CActor::detach_Vehicle()
{
    if (!m_holder)
        return;
    CCar* car = smart_cast<CCar*>(m_holder);
    if (!car)
        return;
    CPHShellSplitterHolder* sh = car->PPhysicsShell()->SplitterHolder();
    if (sh)
        sh->Deactivate();
    if (!character_physics_support()->movement()->ActivateBoxDynamic(0))
    {
        if (sh)
            sh->Activate();
        return;
    }
    if (sh)
        sh->Activate();
    car->m_coop_lean = false;
    if (this == Actor() && (xrnet_is_guest() || car->coop_host_passenger()))
        car->coop_exit_near(Position()); // COOP: a passenger's way out is the door beside its (mirrored) seat
    m_holder->detach_Actor(); //

    character_physics_support()->movement()->SetPosition(m_holder->ExitPosition());
    character_physics_support()->movement()->SetVelocity(m_holder->ExitVelocity());

    r_model_yaw = -m_holder->Camera()->yaw;
    r_torso.yaw = r_model_yaw;
    r_model_yaw_dest = r_model_yaw;
    m_holder = NULL;
    SetCallbacks();
    IKinematicsAnimated* V = smart_cast<IKinematicsAnimated*>(Visual());
    R_ASSERT(V);
    V->PlayCycle(m_anims->m_normal.legs_idle);
    V->PlayCycle(m_anims->m_normal.m_torso_idle);
    m_holderID = u16(-1);

    //.	SetWeaponHideState(whs_CAR, FALSE);
    SetWeaponHideState(INV_STATE_CAR, false);
    if (xrnet_is_guest() && this == Actor())
        coop_send_ride(u16(-1), Position()); // after SetPosition(ExitPosition()): the host stands us there
    else if (this == Actor())
        coop_host_ride(u16(-1), false);

    this->callback(GameObject::eDetachVehicle)(car->lua_game_object());
}

bool CActor::use_Vehicle(CHolderCustom* object)
{
    //	CHolderCustom* vehicle=smart_cast<CHolderCustom*>(object);
    CHolderCustom* vehicle = object;
    Fvector center;
    Center(center);
    if (m_holder)
    {
        if (!vehicle && m_holder->Use(Device.vCameraPosition, Device.vCameraDirection, center))
            detach_Vehicle();
        else
        {
            if (m_holder == vehicle)
                if (m_holder->Use(Device.vCameraPosition, Device.vCameraDirection, center))
                    detach_Vehicle();
        }
        return true;
    }
    else
    {
        if (vehicle)
        {
            if (vehicle->Use(Device.vCameraPosition, Device.vCameraDirection, center))
            {
                if (pCamBobbing)
                {
                    Cameras().RemoveCamEffector(eCEBobbing);
                    pCamBobbing = NULL;
                }

                attach_Vehicle(vehicle);
            }

            else if (auto car = smart_cast<CCar*>(vehicle))
            {
                this->callback(GameObject::eUseVehicle)(car->lua_game_object());
            }

            return true;
        }
        return false;
    }
}

void CActor::on_requested_spawn(CObject* object)
{
    CCar* car = smart_cast<CCar*>(object);
    //attach_Vehicle(car);

    // insead of immediate attach, we set a pending car to be attached in Actor::UpdateCl after 10 frames

    m_pending_car = car;
    m_pending_car_frames = 10;
}

void CActor::coop_test_enter_car(CHolderCustom* h)
{
    CCar* car = smart_cast<CCar*>(h);
    if (!car)
        return;
    Fvector c;
    car->Center(c);
    Fvector side = car->XFORM().i;
    side.y = 0;
    side.normalize_safe();
    Fvector p = c;
    p.mad(side, (xrnet_is_guest() ? 1.f : -1.f) * (car->Radius() * 0.8f + 0.5f)); // the guest on the right, the host on the left
    p.y = car->Position().y + 0.3f;
    character_physics_support()->movement()->SetPosition(p);
    XFORM().c.set(p);
    NET_Packet P;
    u_EventGen(P, GEG_PLAYER_ATTACH_HOLDER, ID());
    P.w_u32(car->ID());
    u_EventSend(P);
    Msg("* COOP: test: Use on [%s] (%.2f m from its centre)", car->cName().c_str(), p.distance_to(c));
}

// ---- COOP: another player's character as a car passenger --------------------------------------------------------
// the car's driver seat, mirrored to the right (the passenger's machine seats it the same way, Car.cpp)
static bool coop_passenger_seat(CCar* car, Fmatrix& out, bool driver)
{
    IKinematics* K = smart_cast<IKinematics*>(car->Visual());
    if (!K)
        return false;
    CInifile* ini = K->LL_UserData();
    if (!ini || !ini->line_exist("car_definition", "driver_place"))
        return false;
    Fmatrix sit = K->LL_GetBoneInstance(K->LL_BoneID(ini->r_string("car_definition", "driver_place"))).mTransform;
    if (!driver)
        sit.c.x = -sit.c.x;
    out.mul_43(car->XFORM(), sit);
    return true;
}

void CActor::coop_set_ride(u16 car_id, const Fvector& out_pos, bool driver)
{
    if (this == Actor())
        return;
    if (car_id == m_coop_ride_car)
    {
        m_coop_ride_driver = driver; // (the seat may change: the host's answer comes after the first ctRide)
        return;
    }
    m_coop_ride_driver = driver;
    IKinematicsAnimated* V = smart_cast<IKinematicsAnimated*>(Visual());
    if (car_id != u16(-1))
    {
        CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(car_id));
        if (!car || !V)
            return;
        m_coop_ride_car = car_id;
        character_physics_support()->movement()->DestroyCharacter(); // no capsule: it must not shove the car
        V->PlayCycle(m_vehicle_anims->m_vehicles_type_collections[car->DriverAnimationType()].idles[0], FALSE);
        Msg("* COOP: player [%s] rides in [%s] as the %s", cName().c_str(), car->cName().c_str(), driver ? "driver" : "passenger");
    }
    else
    {
        m_coop_ride_car = u16(-1);
        // the capsule comes back where the guest got out, not in the seat (inside the car it would shove the car away)
        XFORM().c.set(_valid(out_pos) ? out_pos : Position());
        character_physics_support()->movement()->CreateCharacter();
        character_physics_support()->movement()->SetPosition(XFORM().c);
        if (V)
        {
            V->PlayCycle(m_anims->m_normal.legs_idle);
            V->PlayCycle(m_anims->m_normal.m_torso_idle);
        }
        Msg("* COOP: player [%s] got out of the car", cName().c_str());
    }
}

void CActor::coop_ride_update()
{
    CCar* car = smart_cast<CCar*>(Level().Objects.net_Find(m_coop_ride_car));
    Fmatrix seat;
    if (!car || car->getDestroy() || !coop_passenger_seat(car, seat, m_coop_ride_driver))
    {
        coop_set_ride(u16(-1), Position());
        return;
    }
    XFORM().set(seat);
    // leaning out of the window with a weapon: 0.35 m out beside its seat, facing where it aims, the weapon's aiming
    // pose on the upper body (the legs keep the seat)
    CWeapon* W = smart_cast<CWeapon*>(inventory().ActiveItem());
    const bool lean = !m_coop_ride_driver && W && W->GetState() != CHUDState::eHiding && W->GetState() != CHUDState::eHidden; // (not one being put away)
    IKinematicsAnimated* V = smart_cast<IKinematicsAnimated*>(Visual());
    if (lean)
    {
        Fvector rel, side = car->XFORM().i;
        rel.sub(seat.c, car->XFORM().c);
        Fvector c;
        c.mad(seat.c, side, rel.dotproduct(side) < 0.f ? -0.35f : 0.35f);
        XFORM().rotateY(-r_torso.yaw);
        XFORM().c = c;
        r_model_yaw = r_torso.yaw;
        u32 slot = W->animation_slot();
        if (slot == 8 || slot == 9)
            slot = 2;
        if (V && slot >= 1 && slot <= _total_anim_slots_)
        {
            STorsoWpn& TW = m_anims->m_normal.m_torso[slot - 1];
            const MotionID M = (W->m_coop_remote_zoom && TW.zoom) ? TW.zoom : TW.moving[STorsoWpn::eIdle];
            static u16 torso_part = BI_NONE;
            if (torso_part == BI_NONE)
                torso_part = V->LL_PartID("torso");
            if (M && torso_part != BI_NONE && m_current_torso != M)
            {
                V->PlayCycle(torso_part, M);
                m_current_torso = M;
            }
        }
    }
    if (lean != m_coop_ride_lean)
    {
        m_coop_ride_lean = lean;
        Msg("* COOP: player [%s] %s the window of [%s]%s%s", cName().c_str(), lean ? "leans out of" : "sits back from", car->cName().c_str(),
            lean ? " with " : "", lean ? W->cNameSect().c_str() : "");
        if (!lean && V)
        {
            m_current_torso = MotionID();
            V->PlayCycle(m_vehicle_anims->m_vehicles_type_collections[car->DriverAnimationType()].idles[0], FALSE);
        }
    }
}

// COOP: our player rides as a passenger - a weapon slot key leans it out of the window (the weapon works, the view is
// out of the window); putting the weapon away, or getting out, sits it back
void CActor::coop_passenger_lean(bool on)
{
    CCar* car = smart_cast<CCar*>(m_holder);
    if (!car || car->m_coop_lean == on || (on && !car->coop_local_passenger()))
        return;
    car->m_coop_lean = on;
    SetWeaponHideState(INV_STATE_CAR, !on);
    Msg("* COOP: our player %s the window of [%s]", on ? "leans out of" : "sits back from", car->cName().c_str());
}

void CActor::coop_passenger_lean_update()
{
    CCar* car = smart_cast<CCar*>(m_holder);
    if (!car || !car->m_coop_lean)
        return;
    if (!car->coop_local_passenger() || (inventory().GetActiveSlot() == NO_ACTIVE_SLOT && inventory().GetNextActiveSlot() == NO_ACTIVE_SLOT))
    {
        coop_passenger_lean(false);
        return;
    }
    if (CCameraBase* C = car->Camera()) // the body (and what the others see) aims where we look
    {
        r_torso.yaw = C->GetWorldYaw();
        r_torso.pitch = C->GetWorldPitch();
        r_model_yaw = r_torso.yaw;
    }
}

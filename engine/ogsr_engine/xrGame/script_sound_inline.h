////////////////////////////////////////////////////////////////////////////
//	Module 		: script_sound_inline.h
//	Created 	: 06.02.2004
//  Modified 	: 06.02.2004
//	Author		: Dmitriy Iassenev
//	Description : XRay Script sound class inline functions
////////////////////////////////////////////////////////////////////////////

#pragma once

IC u32 CScriptSound::Length()
{
    VERIFY(m_sound._handle());
    return iFloor(m_sound.get_length_sec() * 1000.0f);
}

IC void CScriptSound::Play(CScriptGameObject* object) { Play(object, 0.f, 0); }

IC void CScriptSound::Play(CScriptGameObject* object, float delay) { Play(object, delay, 0); }

IC void CScriptSound::PlayAtPos(CScriptGameObject* object, const Fvector& position) { PlayAtPos(object, position, 0.f, 0); }

IC void CScriptSound::PlayAtPos(CScriptGameObject* object, const Fvector& position, float delay) { PlayAtPos(object, position, delay, 0); }

IC void CScriptSound::SetMinDistance(const float fMinDistance)
{
    VERIFY(m_sound._handle());
    m_sound.set_range(fMinDistance, GetMaxDistance());
}

IC void CScriptSound::SetMaxDistance(const float fMaxDistance)
{
    VERIFY(m_sound._handle());
    m_sound.set_range(GetMinDistance(), fMaxDistance);
}

IC const float CScriptSound::GetFrequency() const
{
    VERIFY(m_sound._handle());
    return (m_sound.get_params()->freq);
}

IC const float CScriptSound::GetMinDistance() const
{
    VERIFY(m_sound._handle());
    return (m_sound.get_params()->min_distance);
}

IC const float CScriptSound::GetMaxDistance() const
{
    VERIFY(m_sound._handle());
    return (m_sound.get_params()->max_distance);
}

IC const float CScriptSound::GetVolume() const
{
    VERIFY(m_sound._handle());
    return (m_sound.get_params()->volume);
}

IC bool CScriptSound::IsPlaying() const
{
    VERIFY(m_sound._handle());
    return (!!m_sound._feedback());
}

IC void CScriptSound::Stop()
{
    VERIFY(m_sound._handle());
    m_sound.stop();
    coop_ws_stop(this);
}

IC void CScriptSound::StopDeffered()
{
    VERIFY(m_sound._handle());
    m_sound.stop_deffered();
    coop_ws_stop(this);
}

IC void CScriptSound::SetPosition(const Fvector& position)
{
    VERIFY(m_sound._handle());
    m_sound.set_position(position);
    coop_ws_move(this, position);
}

IC void CScriptSound::SetFrequency(float frequency)
{
    VERIFY(m_sound._handle());
    m_sound.set_frequency(frequency);
    coop_ws_set(this, -1.f, frequency);
}

IC void CScriptSound::SetVolume(float volume)
{
    VERIFY(m_sound._handle());
    m_sound.set_volume(volume);
    coop_ws_set(this, volume, -1.f);
}

IC const CSound_params* CScriptSound::GetParams()
{
    VERIFY(m_sound._handle());
    return (m_sound.get_params());
}

IC void CScriptSound::SetParams(CSound_params* sound_params)
{
    VERIFY(m_sound._handle());
    m_sound.set_params(sound_params);
}

IC void CScriptSound::SetTime(float t)
{
    VERIFY(m_sound._handle());
    m_sound.set_time(t);
}
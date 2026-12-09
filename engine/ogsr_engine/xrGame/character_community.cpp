//////////////////////////////////////////////////////////////////////////
// character_community.cpp:		структура представления группировки
//
//////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "character_community.h"

//////////////////////////////////////////////////////////////////////////
COMMUNITY_DATA::COMMUNITY_DATA(CHARACTER_COMMUNITY_INDEX idx, CHARACTER_COMMUNITY_ID idn, LPCSTR team_str)
{
    index = idx;
    id = idn;
    team = (u8)atoi(team_str);
}

//////////////////////////////////////////////////////////////////////////
CHARACTER_COMMUNITY::GOODWILL_TABLE CHARACTER_COMMUNITY::m_relation_table;
CHARACTER_COMMUNITY::SYMPATHY_TABLE CHARACTER_COMMUNITY::m_sympathy_table;

//////////////////////////////////////////////////////////////////////////
CHARACTER_COMMUNITY::CHARACTER_COMMUNITY() { m_current_index = NO_COMMUNITY_INDEX; }
CHARACTER_COMMUNITY::~CHARACTER_COMMUNITY() {}

void CHARACTER_COMMUNITY::set(CHARACTER_COMMUNITY_ID id) { m_current_index = IdToIndex(id); }

CHARACTER_COMMUNITY_ID CHARACTER_COMMUNITY::id() const { return IndexToId(m_current_index); }

// co-op (security audit 2026-12-09): the index can come from the network (a host's spawn data) - out of range it
// read a vector header from anywhere in memory. Out of range = no team / neutral.
u8 CHARACTER_COMMUNITY::team() const
{
    if (m_current_index < 0 || m_current_index >= (int)m_pItemDataVector->size())
        return 0;
    return (*m_pItemDataVector)[m_current_index].team;
}

void CHARACTER_COMMUNITY::InitIdToIndex()
{
    section_name = "game_relations";
    line_name = "communities";

    m_relation_table.set_table_params("communities_relations");
    m_sympathy_table.set_table_params("communities_sympathy", 1);
}

CHARACTER_GOODWILL CHARACTER_COMMUNITY::relation(CHARACTER_COMMUNITY_INDEX to) { return relation(m_current_index, to); }

CHARACTER_GOODWILL CHARACTER_COMMUNITY::relation(CHARACTER_COMMUNITY_INDEX from, CHARACTER_COMMUNITY_INDEX to)
{
    const int n = (int)m_relation_table.table().size();
    if (from < 0 || from >= n || to < 0 || to >= n) // (co-op security audit: indexes from the network)
        return 0;
    if (to >= (int)m_relation_table.table()[from].size())
        return 0;
    return m_relation_table.table()[from][to];
}

float CHARACTER_COMMUNITY::sympathy(CHARACTER_COMMUNITY_INDEX comm)
{
    if (comm < 0 || comm >= (int)m_sympathy_table.table().size()) // (co-op security audit: an index from the network)
        return 0.f;
    return m_sympathy_table.table()[comm][0];
}

void CHARACTER_COMMUNITY::DeleteIdToIndexData()
{
    m_relation_table.clear();
    m_sympathy_table.clear();
    inherited::DeleteIdToIndexData();
}
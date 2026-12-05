#include "stdafx.h"
#include "UICoopRewardWnd.h"
#include "xrUIXmlParser.h"
#include "UIXmlInit.h"
#include "UIStatic.h"
#include "UI3tButton.h"
#include "UIFrameWindow.h"
#include "UIListWnd.h"
#include "UIListItemEx.h"
#include "UIIconParams.h"
#include "../HUDManager.h"
#include "../Level.h"
#include "../string_table.h"
#include "../xr_level_controller.h"
#include "../coop_party.h"
#include "../coop_trade.h"
#include "../xr_3da/xr_input.h"
#include "../game_cl_base.h"

// the original script window's layout (ui_ogse_random_reward_choose_item.script)
#define COOP_REWARD_XML "ui_ogse_random_reward_choose_item_wnd.xml"

template <class T>
static T* coop_child(CUIWindow* parent)
{
    T* w = xr_new<T>();
    w->SetAutoDelete(true);
    parent->AttachChild(w);
    return w;
}

static CGameFont* font16() { return HUD().Font().pFontLetterica16Russian; }
static CGameFont* font18() { return HUD().Font().pFontLetterica18Russian; }

static xr_string translate(LPCSTR id) { return CStringTable().translate(id).c_str(); }
static xr_string inv_name(const shared_str& section) { return translate(READ_IF_EXISTS(pSettings, r_string, section, "inv_name", section.c_str())); }

// one list row, as select_actor_items in the script: number, name, price, count (rounds for ammo)
class CUICoopRewardRow : public CUIListItemEx
{
public:
    CUIStatic *num, *name, *cost, *count;
    CUICoopRewardRow(int n, const SCoopRewardItem& it, u32 shown_count)
    {
        SetWndRect(0, 0, 320, 22);
        const u32 c = color_argb(255, 216, 186, 140);
        auto cell = [&](float x, float w) {
            CUIStatic* s = coop_child<CUIStatic>(this);
            s->SetWndRect(x, 0, w, 22);
            s->SetFont(font16());
            s->SetTextColor(c);
            return s;
        };
        num = cell(0, 20);
        name = cell(25, 205);
        cost = cell(210, 40);
        count = cell(270, 40);
        string64 t;
        xr_sprintf(t, "%d", n);
        num->SetText(t);
        name->SetText(inv_name(it.section).c_str());
        xr_sprintf(t, "%u%s", it.price, translate("rub_string").c_str());
        cost->SetText(t);
        u32 shown = shown_count;
        if (strstr(it.section.c_str(), "ammo_"))
            shown *= READ_IF_EXISTS(pSettings, r_u32, it.section, "box_size", 1);
        xr_sprintf(t, "%u", shown);
        count->SetText(t);
    }
};

CUI3tButton* CUICoopRewardWnd::Text(float x, float y, CGameFont* font, u32 color)
{
    CUI3tButton* w = coop_child<CUI3tButton>(this);
    w->Init(x, y, 200, 10);
    w->SetFont(font);
    w->SetTextColor(color);
    w->SetTextAlignment(CGameFont::alLeft);
    return w;
}

CUICoopRewardWnd::CUICoopRewardWnd()
{
    CUIXml xml;
    R_ASSERT3(xml.Init(CONFIG_PATH, UI_PATH, COOP_REWARD_XML), "xml file not found", COOP_REWARD_XML);
    CUIXmlInit xi;
    Init(100, 100, 900, 700);

    for (LPCSTR st : {"back_video", "background", "back_video2", "background2", "item_frame", "item_frame2", "actor_frame"})
        xi.InitStatic(xml, st, 0, coop_child<CUIStatic>(this));
    xi.InitFrameWindow(xml, "list_frame", 0, coop_child<CUIFrameWindow>(this));
    xi.InitFrameWindow(xml, "list2_frame", 0, coop_child<CUIFrameWindow>(this));
    xi.InitListWnd(xml, "list", 0, m_list = coop_child<CUIListWnd>(this));
    xi.InitListWnd(xml, "list2", 0, m_list2 = coop_child<CUIListWnd>(this));
    m_list->ShowSelectedItem(true);
    m_list2->ShowSelectedItem(true);
    for (LPCSTR b : {"window_name", "window_name2", "caption1", "caption2", "caption3"})
        xi.Init3tButton(xml, b, 0, coop_child<CUI3tButton>(this));
    xi.Init3tButton(xml, "btn_take_item", 0, m_take_items = coop_child<CUI3tButton>(this));
    xi.Init3tButton(xml, "btn_take_money", 0, m_take_money = coop_child<CUI3tButton>(this));

    // DrawMoney / DrawTaskName of the script (money_x = 215, money_y = 67)
    m_money_text = Text(215 - 100, 67, font16(), color_argb(255, 255, 255, 255));
    m_task_text = Text(215 - 10 - 100, 67 - 25, font18(), color_argb(255, 255, 255, 255));
    for (int s = 0; s < 2; ++s)
    {
        m_icon[s] = coop_child<CUIStatic>(this);
        m_icon[s]->Show(false);
        m_icon_name[s] = coop_child<CUI3tButton>(this);
        m_icon_name[s]->SetFont(font16());
        m_icon_name[s]->SetTextColor(color_argb(95, 255, 255, 255));
        m_icon_name[s]->Show(false);
    }
    Hide();
}

void CUICoopRewardWnd::Open(const shared_str& task, u32 money, const xr_vector<SCoopRewardItem>& items)
{
    m_task = task;
    m_money = money;
    m_items = items;
    m_taken.clear();
    m_sent = false;
    m_task_text->SetText(translate(task.c_str()).c_str());
    for (int s = 0; s < 2; ++s)
    {
        m_icon[s]->Show(false);
        m_icon_name[s]->Show(false);
    }
    Refill();
}

u32 CUICoopRewardWnd::Left() const
{
    u32 spent = 0;
    for (auto& t : m_taken)
        spent += t.price * t.count;
    return spent > m_money ? 0 : m_money - spent;
}

void CUICoopRewardWnd::Refill()
{
    m_list->RemoveAll();
    m_list2->RemoveAll();
    m_row_item.clear();
    int n = 0;
    for (int i = 0; i < int(m_items.size()); ++i)
        if (m_items[i].count)
        {
            m_list->AddItem<CUIListItem>(xr_new<CUICoopRewardRow>(++n, m_items[i], m_items[i].count));
            m_row_item.push_back(i);
        }
    n = 0;
    for (auto& t : m_taken)
        m_list2->AddItem<CUIListItem>(xr_new<CUICoopRewardRow>(++n, t, t.count));
    string64 s;
    xr_sprintf(s, "%u%s", Left(), translate("rub_string").c_str());
    m_money_text->SetText(s);
    m_take_items->Enable(!m_taken.empty());
}

void CUICoopRewardWnd::TakeOne(int row)
{
    if (row < 0 || row >= int(m_row_item.size()))
        return;
    SCoopRewardItem& it = m_items[m_row_item[row]];
    auto t = std::find_if(m_taken.begin(), m_taken.end(), [&](const SCoopRewardItem& e) { return e.section == it.section; });
    if (Left() < it.price)
        return coop_notice(coop_msg("coop_reward_too_much").c_str());
    if (t == m_taken.end() && m_taken.size() >= 3)
        return coop_notice(coop_msg("coop_reward_3_kinds").c_str());
    if (t == m_taken.end())
        m_taken.push_back({it.section, 1, it.price});
    else
        ++t->count;
    --it.count;
    Refill();
}

void CUICoopRewardWnd::ReturnOne(int row)
{
    if (row < 0 || row >= int(m_taken.size()))
        return;
    SCoopRewardItem& t = m_taken[row];
    for (auto& it : m_items)
        if (it.section == t.section)
            ++it.count;
    if (--t.count == 0)
        m_taken.erase(m_taken.begin() + row);
    Refill();
}

// DrawCurItem / DrawCurItemName of the script: the clicked item's icon (half size) and name above its list
void CUICoopRewardWnd::ShowSelected(int side, const shared_str& section)
{
    const float cx = side ? 700.f : 300.f, cy = 100.f;
    const float tw = READ_IF_EXISTS(pSettings, r_u32, section, "inv_grid_width", 1) * 50.f;
    const float th = READ_IF_EXISTS(pSettings, r_u32, section, "inv_grid_height", 1) * 50.f;
    CIconParams(section).set_shader(m_icon[side]);
    m_icon[side]->Init(cx - tw / 4, cy - th / 4, tw / 2, th / 2);
    m_icon[side]->SetStretchTexture(true);
    m_icon[side]->Show(true);
    m_icon_name[side]->Init(cx - 100, 55, 200, 10);
    m_icon_name[side]->SetText(inv_name(section).c_str());
    m_icon_name[side]->Show(true);
}

void CUICoopRewardWnd::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
    CUIWindow* list = pWnd;
    while (list && list != m_list && list != m_list2)
        list = list->GetParent();
    if (list && (msg == LIST_ITEM_CLICKED || msg == WINDOW_LBUTTON_DB_CLICK))
    {
        const int row = static_cast<CUIListWnd*>(list)->GetSelectedItem();
        if (list == m_list && row >= 0 && row < int(m_row_item.size()))
        {
            const shared_str sect = m_items[m_row_item[row]].section;
            if (msg == WINDOW_LBUTTON_DB_CLICK)
                TakeOne(row);
            ShowSelected(0, sect);
        }
        else if (list == m_list2 && row >= 0 && row < int(m_taken.size()))
        {
            const shared_str sect = m_taken[row].section;
            if (msg == WINDOW_LBUTTON_DB_CLICK)
                ReturnOne(row);
            ShowSelected(1, sect);
        }
        return;
    }
    if (msg == BUTTON_CLICKED)
    {
        if (pWnd == m_take_items && !m_taken.empty())
            return Finish(false);
        if (pWnd == m_take_money)
            return Finish(true);
    }
    inherited::SendMessage(pWnd, msg, pData);
}

void CUICoopRewardWnd::Finish(bool money)
{
    if (!m_sent)
    {
        m_sent = true;
        xr_vector<std::pair<shared_str, u32>> picks;
        if (!money)
            for (auto& t : m_taken)
                picks.emplace_back(t.section, t.count);
        coop_reward_guest_send_pick(money, picks);
    }
    if (IsShown())
        Game().StartStopMenu(this, true);
}

void CUICoopRewardWnd::TakeMoney() { Finish(true); }

void CUICoopRewardWnd::Hide()
{
    inherited::Hide();
    if (!m_sent && m_task.size()) // closed some other way: like the single-player picker, that's the money
    {
        m_sent = true;
        coop_reward_guest_send_pick(true, {});
    }
}

void CUICoopRewardWnd::TestPickFirst()
{
    for (int r = 0; r < int(m_row_item.size()); ++r)
        if (m_items[m_row_item[r]].price <= Left())
        {
            ShowSelected(0, m_items[m_row_item[r]].section);
            TakeOne(r);
            break;
        }
    Finish(m_taken.empty());
}

bool CUICoopRewardWnd::OnKeyboard(int dik, EUIMessages keyboard_action)
{
    if (keyboard_action == WINDOW_KEY_PRESSED && dik == DIK_ESCAPE)
    {
        Finish(true);
        return true;
    }
    return inherited::OnKeyboard(dik, keyboard_action);
}

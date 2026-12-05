#pragma once
// COOP guest: OGSR's quest reward picker for the guest - the same offer the host's game made, in the same window as the
// original script one (ui_ogse_random_reward_choose_item_wnd.xml, same rows / fonts / item icon). Double-click an item
// on the left to take one (within the reward money, at most 3 kinds), double-click one on the right to put it back;
// "take items" or "take money" (= the whole reward money, also on Esc). The host checks the pick and spawns it.

#include "UIDialogWnd.h"

class CUIStatic;
class CUI3tButton;
class CUIListWnd;

struct SCoopRewardItem
{
    shared_str section;
    u32 count = 0;
    u32 price = 0;
};

class CUICoopRewardWnd : public CUIDialogWnd
{
    typedef CUIDialogWnd inherited;

public:
    CUICoopRewardWnd();

    void Open(const shared_str& task, u32 money, const xr_vector<SCoopRewardItem>& items);
    void TakeMoney(); // send "the money" and close
    void TestPickFirst(); // test hook: take one of the first affordable item, then "take items"

    virtual void SendMessage(CUIWindow* pWnd, s16 msg, void* pData);
    virtual bool OnKeyboard(int dik, EUIMessages keyboard_action);
    virtual void Hide();
    virtual bool StopAnyMove() { return true; }

private:
    void Refill();
    void Finish(bool money);
    u32 Left() const;
    void TakeOne(int offer_row);
    void ReturnOne(int taken_row);
    void ShowSelected(int side, const shared_str& section);
    CUI3tButton* Text(float x, float y, CGameFont* font, u32 color);

    CUIListWnd* m_list{}; // what the trader offers
    CUIListWnd* m_list2{}; // what you take
    CUI3tButton* m_take_items{};
    CUI3tButton* m_take_money{};
    CUI3tButton* m_money_text{};
    CUI3tButton* m_task_text{};
    CUIStatic* m_icon[2]{}; // the clicked item, per side
    CUI3tButton* m_icon_name[2]{};

    shared_str m_task;
    u32 m_money = 0;
    xr_vector<SCoopRewardItem> m_items; // offer (count = still on offer)
    xr_vector<SCoopRewardItem> m_taken;
    xr_vector<int> m_row_item; // left list row -> m_items index
    bool m_sent = false;
};

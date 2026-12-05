#pragma once
// COOP: player-to-player trade window (same layout as the NPC trade window, trade.xml).
// Left: your inventory + your offer (items and money you type in); right: the partner's offer + inventory (view only).
// Both press Accept; the host swaps everything at once. Any change to an offer clears both accepts.

#include "UIDialogWnd.h"

class CActor;
class CUIDragDropListEx;
class CUICellItem;
class CUIStatic;
class CUIMultiTextStatic;
class CUI3tButton;
class CUIEditBox;
class CUICharacterInfo;
class CUIPropertiesBox;

class CUICoopTradeWnd : public CUIDialogWnd
{
    typedef CUIDialogWnd inherited;

public:
    CUICoopTradeWnd();
    virtual ~CUICoopTradeWnd();

    // from the host
    void OpenWith(CActor* partner);
    void OnPartnerOffer(u32 money, const xr_vector<u16>& ids);
    void OnAcceptState(bool mine, bool partner);
    void OnMoneyChanged();
    void CloseFromHost();

    u16 PartnerID() const { return m_partner_id; }
    bool AcceptedMine() const { return m_acc_mine; }

    virtual void Show();
    virtual void Hide();
    virtual void Update();
    virtual void SendMessage(CUIWindow* pWnd, s16 msg, void* pData);
    virtual bool OnKeyboard(int dik, EUIMessages keyboard_action);
    virtual bool OnMouse(float x, float y, EUIMessages mouse_action);
    virtual bool StopAnyMove() { return true; }

    // test hook: offer these items + money and accept
    void TestOfferAndAccept(const xr_vector<u16>& ids, u32 money);

private:
    void Init();
    void Refill();
    void UpdateTexts();
    void SendOffer();
    void ToggleItems(CUICellItem* itm, bool all);
    void ActivatePropertiesBox(CUICellItem* itm);
    CActor* Partner() const;

    bool OnItemDrop(CUICellItem* itm);
    bool OnItemStartDrag(CUICellItem* itm);
    bool OnItemDbClick(CUICellItem* itm);
    bool OnItemSelected(CUICellItem* itm);
    bool OnItemRButtonClick(CUICellItem* itm);
    void BindLists(CUIDragDropListEx* lst);

    CUIStatic* m_top{};
    CUIStatic* m_bottom{};
    CUIStatic* m_our_icon{};
    CUIStatic* m_others_icon{};
    CUICharacterInfo* m_our_info{};
    CUICharacterInfo* m_others_info{};
    CUIStatic* m_our_bag_wnd{};
    CUIStatic* m_others_bag_wnd{};
    CUIStatic* m_our_money{};
    CUIStatic* m_others_money{};
    CUIStatic* m_our_trade_wnd{};
    CUIStatic* m_others_trade_wnd{};
    CUIMultiTextStatic* m_our_caption{};
    CUIMultiTextStatic* m_others_caption{};
    CUIDragDropListEx* m_our_bag{};
    CUIDragDropListEx* m_others_bag{};
    CUIDragDropListEx* m_our_offer_list{};
    CUIDragDropListEx* m_others_offer_list{};
    CUI3tButton* m_accept_btn{};
    CUI3tButton* m_leave_btn{};
    CUIEditBox* m_money_edit{};
    CUIStatic* m_status{};
    CUIPropertiesBox* m_props{};
    CUICellItem* m_props_item{};

    u16 m_partner_id{0xffff};
    xr_vector<u16> m_my_items;
    u32 m_my_money{};
    xr_vector<u16> m_partner_items;
    u32 m_partner_money{};
    bool m_acc_mine{}, m_acc_partner{};
    bool m_closing_by_host{};
    bool m_refill{};
    u32 m_our_frame{}, m_others_frame{};
};

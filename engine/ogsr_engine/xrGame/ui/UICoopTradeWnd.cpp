#include "stdafx.h"
#include "../string_table.h"
#include "UICoopTradeWnd.h"
#include "xrUIXmlParser.h"
#include "UIXmlInit.h"
#include "UIStatic.h"
#include "UIMultiTextStatic.h"
#include "UI3tButton.h"
#include "UIEditBox.h"
#include "UICharacterInfo.h"
#include "UIDragDropListEx.h"
#include "UICellItem.h"
#include "UICellItemFactory.h"
#include "UIPropertiesBox.h"
#include "UIListBoxItem.h"
#include "UIInventoryUtilities.h"
#include "../HUDManager.h"
#include "../Level.h"
#include "../Actor.h"
#include "../Inventory.h"
#include "../inventory_item.h"
#include "../xr_level_controller.h"
#include "../coop_trade.h"
#include "../xr_3da/xr_input.h"
#include "../game_cl_base.h"
#include <format>

#define COOP_TRADE_XML "trade.xml"

CUICoopTradeWnd::CUICoopTradeWnd()
{
    Init();
    Hide();
}

CUICoopTradeWnd::~CUICoopTradeWnd()
{
    m_our_bag->ClearAll(true);
    m_others_bag->ClearAll(true);
    m_our_offer_list->ClearAll(true);
    m_others_offer_list->ClearAll(true);
}

template <class T>
static T* coop_child(CUIWindow* parent)
{
    T* w = xr_new<T>();
    w->SetAutoDelete(true);
    parent->AttachChild(w);
    return w;
}

void CUICoopTradeWnd::Init()
{
    CUIXml xml;
    R_ASSERT3(xml.Init(CONFIG_PATH, UI_PATH, COOP_TRADE_XML), "xml file not found", COOP_TRADE_XML);
    CUIXmlInit xi;
    xi.InitWindow(xml, "main", 0, this);

    xi.InitStatic(xml, "top_background", 0, m_top = coop_child<CUIStatic>(this));
    xi.InitStatic(xml, "bottom_background", 0, m_bottom = coop_child<CUIStatic>(this));

    xi.InitStatic(xml, "static_icon", 0, m_our_icon = coop_child<CUIStatic>(this));
    xi.InitStatic(xml, "static_icon", 1, m_others_icon = coop_child<CUIStatic>(this));
    // names instead of NPC portraits (CUICharacterInfo reads the A-Life registry, which has no guest actor)
    for (CUIStatic* icon : {m_our_icon, m_others_icon})
    {
        CUIStatic* name = coop_child<CUIStatic>(icon);
        name->Init(0, 0, icon->GetWidth(), icon->GetHeight());
        name->SetFont(HUD().Font().pFontLetterica18Russian);
        name->SetTextColor(color_rgba(238, 153, 26, 255));
        name->SetTextAlignment(CGameFont::alCenter);
        name->SetTextY(icon->GetHeight() / 2.f - 10.f);
        name->SetText(icon == m_our_icon ? "You" : "Co-op partner");
    }

    xi.InitStatic(xml, "our_bag_static", 0, m_our_bag_wnd = coop_child<CUIStatic>(this));
    xi.InitStatic(xml, "others_bag_static", 0, m_others_bag_wnd = coop_child<CUIStatic>(this));
    xi.InitStatic(xml, "our_money_static", 0, m_our_money = coop_child<CUIStatic>(m_our_bag_wnd));
    xi.InitStatic(xml, "other_money_static", 0, m_others_money = coop_child<CUIStatic>(m_others_bag_wnd));

    xi.InitStatic(xml, "static", 0, m_our_trade_wnd = coop_child<CUIStatic>(this));
    xi.InitStatic(xml, "static", 1, m_others_trade_wnd = coop_child<CUIStatic>(this));
    xi.InitMultiTextStatic(xml, "price_mt_static", 0, m_our_caption = coop_child<CUIMultiTextStatic>(m_our_trade_wnd));
    xi.InitMultiTextStatic(xml, "price_mt_static", 0, m_others_caption = coop_child<CUIMultiTextStatic>(m_others_trade_wnd));

    xi.InitDragDropListEx(xml, "dragdrop_list", 0, m_our_bag = coop_child<CUIDragDropListEx>(m_our_bag_wnd));
    xi.InitDragDropListEx(xml, "dragdrop_list", 1, m_others_bag = coop_child<CUIDragDropListEx>(m_others_bag_wnd));
    xi.InitDragDropListEx(xml, "dragdrop_list", 2, m_our_offer_list = coop_child<CUIDragDropListEx>(m_our_trade_wnd));
    xi.InitDragDropListEx(xml, "dragdrop_list", 3, m_others_offer_list = coop_child<CUIDragDropListEx>(m_others_trade_wnd));

    xi.InitAutoStatic(xml, "auto_static", this);

    xi.Init3tButton(xml, "button", 0, m_accept_btn = coop_child<CUI3tButton>(this));
    xi.Init3tButton(xml, "button", 1, m_leave_btn = coop_child<CUI3tButton>(this));

    // money you put in: an edit box where the NPC window shows the price of your items
    m_money_edit = coop_child<CUIEditBox>(m_our_trade_wnd);
    m_money_edit->Init(230.f, 10.f, 90.f, 24.f);
    m_money_edit->InitTexture("ui_linetext_e");
    m_money_edit->SetFont(HUD().Font().pFontLetterica18Russian);
    m_money_edit->SetTextColor(color_rgba(240, 215, 185, 255));
    m_money_edit->SetNumbersOnly(true);
    m_money_edit->SetMaxCharCount(9);
    m_money_edit->SetMessageTarget(this);

    // status line between the offers and the buttons
    m_status = coop_child<CUIStatic>(this);
    m_status->Init(340.f, 706.f, 329.f, 24.f);
    m_status->SetFont(HUD().Font().pFontLetterica16Russian);
    m_status->SetTextColor(color_rgba(238, 153, 26, 255));
    m_status->SetTextAlignment(CGameFont::alCenter);

    m_props = coop_child<CUIPropertiesBox>(this);
    m_props->Init(0, 0, 300, 300);
    m_props->Hide();

    BindLists(m_our_bag);
    BindLists(m_others_bag);
    BindLists(m_our_offer_list);
    BindLists(m_others_offer_list);
}

void CUICoopTradeWnd::BindLists(CUIDragDropListEx* lst)
{
    lst->m_f_item_drop = fastdelegate::MakeDelegate(this, &CUICoopTradeWnd::OnItemDrop);
    lst->m_f_item_start_drag = fastdelegate::MakeDelegate(this, &CUICoopTradeWnd::OnItemStartDrag);
    lst->m_f_item_db_click = fastdelegate::MakeDelegate(this, &CUICoopTradeWnd::OnItemDbClick);
    lst->m_f_item_selected = fastdelegate::MakeDelegate(this, &CUICoopTradeWnd::OnItemSelected);
    lst->m_f_item_rbutton_click = fastdelegate::MakeDelegate(this, &CUICoopTradeWnd::OnItemRButtonClick);
}

CActor* CUICoopTradeWnd::Partner() const
{
    CObject* O = m_partner_id != 0xffff ? Level().Objects.net_Find(m_partner_id) : nullptr;
    return O ? smart_cast<CActor*>(O) : nullptr;
}

void CUICoopTradeWnd::OpenWith(CActor* partner)
{
    if (!Actor() || !partner)
        return;
    if (IsShown())
        CloseFromHost();
    m_partner_id = partner->ID();
    m_my_items.clear();
    m_partner_items.clear();
    m_my_money = m_partner_money = 0;
    m_acc_mine = m_acc_partner = false;
    m_money_edit->SetText("0");

    // close whatever is open (inventory, PDA ...) and show the trade window
    if (CUIDialogWnd* mir = HUD().GetUI()->MainInputReceiver())
        Game().StartStopMenu(mir, true);
    Game().StartStopMenu(this, true);
    Msg("* COOP trade: window open with [%u]", m_partner_id);
}

void CUICoopTradeWnd::Show()
{
    inherited::Show();
    m_closing_by_host = false;
    m_refill = true;
    m_props->Hide();
}

void CUICoopTradeWnd::Hide()
{
    const bool was_shown = IsShown();
    inherited::Hide();
    if (was_shown && !m_closing_by_host && m_partner_id != 0xffff)
        coop_trade_send_close(); // the player closed it: tell the host (and so the partner)
    m_closing_by_host = false;
    m_partner_id = 0xffff;
    m_props->Hide();
    m_our_bag->ClearAll(true);
    m_others_bag->ClearAll(true);
    m_our_offer_list->ClearAll(true);
    m_others_offer_list->ClearAll(true);
}

void CUICoopTradeWnd::CloseFromHost()
{
    if (!IsShown())
        return;
    m_closing_by_host = true;
    Game().StartStopMenu(this, true);
}

void CUICoopTradeWnd::OnPartnerOffer(u32 money, const xr_vector<u16>& ids)
{
    m_partner_money = money;
    m_partner_items = ids;
    m_refill = true;
}

void CUICoopTradeWnd::OnAcceptState(bool mine, bool partner)
{
    m_acc_mine = mine;
    m_acc_partner = partner;
    UpdateTexts();
}

void CUICoopTradeWnd::OnMoneyChanged() { UpdateTexts(); }

void CUICoopTradeWnd::SendOffer()
{
    coop_trade_send_offer(m_my_money, m_my_items);
    m_acc_mine = m_acc_partner = false; // the host clears both on any change; show it right away
    UpdateTexts();
}

static bool coop_offer_has(const xr_vector<u16>& v, u16 id) { return std::find(v.begin(), v.end(), id) != v.end(); }

void CUICoopTradeWnd::Refill()
{
    m_refill = false;
    CActor* partner = Partner();
    if (!Actor() || !partner)
        return;
    m_our_frame = Actor()->inventory().ModifyFrame();
    m_others_frame = partner->inventory().ModifyFrame();

    // drop offered items we no longer carry
    const size_t before = m_my_items.size();
    m_my_items.erase(std::remove_if(m_my_items.begin(), m_my_items.end(),
                                    [](u16 id) {
                                        CObject* O = Level().Objects.net_Find(id);
                                        return !O || O->H_Parent() != Actor();
                                    }),
                     m_my_items.end());
    if (m_my_items.size() != before)
        SendOffer();

    m_our_bag->ClearAll(true);
    m_our_offer_list->ClearAll(true);
    m_others_bag->ClearAll(true);
    m_others_offer_list->ClearAll(true);

    auto fill = [](CInventory& inv, const xr_vector<u16>& offer, CUIDragDropListEx* bag, CUIDragDropListEx* off) {
        TIItemContainer items;
        inv.AddAvailableItems(items, true);
        std::sort(items.begin(), items.end(), InventoryUtilities::GreaterRoomInRuck);
        for (PIItem I : items)
        {
            CUICellItem* cell = create_cell_item(I);
            const bool offered = coop_offer_has(offer, I->object().ID());
            if (!coop_item_shareable(I)) // greyed out: cannot be traded
                cell->SetColor(I->ClrUntradable);
            (offered ? off : bag)->SetItem(cell);
        }
    };
    fill(Actor()->inventory(), m_my_items, m_our_bag, m_our_offer_list);
    fill(partner->inventory(), m_partner_items, m_others_bag, m_others_offer_list);
    UpdateTexts();
}

void CUICoopTradeWnd::UpdateTexts()
{
    if (!Actor())
        return;
    CActor* partner = Partner();
    m_our_caption->GetPhraseByIndex(0)->SetText("%s", CStringTable().translate("coop_trade_your_offer").c_str());
    m_our_caption->GetPhraseByIndex(1)->SetText("%s", CStringTable().translate("coop_trade_money").c_str());
    m_our_caption->GetPhraseByIndex(2)->SetText("%s", "");
    m_others_caption->GetPhraseByIndex(0)->SetText("%s", CStringTable().translate("coop_trade_partner_offer").c_str());
    m_others_caption->GetPhraseByIndex(1)->SetText("%s", CStringTable().translate("coop_trade_money").c_str());
    m_others_caption->GetPhraseByIndex(2)->SetText("%u%s", m_partner_money, CStringTable().translate("rub_string").c_str());
    m_our_money->SetText(std::format("{} RU", Actor()->get_money()).c_str());
    m_others_money->SetText(partner ? std::format("{} RU", partner->get_money()).c_str() : "");

    m_accept_btn->SetText(m_acc_mine ? "Cancel" : "Accept");
    LPCSTR status = "Put items or money in your offer, then both press Accept";
    if (m_acc_mine && m_acc_partner)
        status = "Trading...";
    else if (m_acc_mine)
        status = "You accepted - waiting for your partner";
    else if (m_acc_partner)
        status = "Your partner accepted - press Accept to trade";
    m_status->SetText(status);
}

void CUICoopTradeWnd::Update()
{
    inherited::Update();
    CActor* partner = Partner();
    if (!Actor() || !partner)
        return;
    if (m_refill || Actor()->inventory().ModifyFrame() != m_our_frame || partner->inventory().ModifyFrame() != m_others_frame)
        Refill();
}

void CUICoopTradeWnd::ToggleItems(CUICellItem* itm, bool all)
{
    if (!itm)
        return;
    CUIDragDropListEx* owner = itm->OwnerList();
    if (owner != m_our_bag && owner != m_our_offer_list)
        return; // the partner's side is view only
    const bool to_offer = owner == m_our_bag;
    xr_vector<PIItem> items{(PIItem)itm->m_pData};
    if (all)
        for (u32 i = 0; i < itm->ChildsCount(); ++i)
            items.push_back((PIItem)itm->Child(i)->m_pData);
    bool changed = false;
    for (PIItem I : items)
    {
        const u16 id = I->object().ID();
        if (to_offer)
        {
            if (!coop_item_shareable(I) || coop_offer_has(m_my_items, id))
                continue;
            m_my_items.push_back(id);
        }
        else
            m_my_items.erase(std::remove(m_my_items.begin(), m_my_items.end(), id), m_my_items.end());
        changed = true;
    }
    if (changed)
    {
        SendOffer();
        m_refill = true;
    }
}

void CUICoopTradeWnd::TestOfferAndAccept(const xr_vector<u16>& ids, u32 money)
{
    m_my_items = ids;
    m_my_money = _min(money, Actor() ? Actor()->get_money() : 0u);
    SendOffer();
    coop_trade_send_accept(true);
    m_refill = true;
}

bool CUICoopTradeWnd::OnItemStartDrag(CUICellItem* itm)
{
    CUIDragDropListEx* owner = itm->OwnerList();
    return owner == m_others_bag || owner == m_others_offer_list; // true = no drag
}

bool CUICoopTradeWnd::OnItemDrop(CUICellItem* itm)
{
    CUIDragDropListEx* from = itm->OwnerList();
    CUIDragDropListEx* to = CUIDragDropListEx::m_drag_item ? CUIDragDropListEx::m_drag_item->BackList() : nullptr;
    if (!from || !to || from == to)
        return true;
    if ((from == m_our_bag && to == m_our_offer_list) || (from == m_our_offer_list && to == m_our_bag))
        ToggleItems(itm, pInput->iGetAsyncKeyState(DIK_LSHIFT) || pInput->iGetAsyncKeyState(DIK_RSHIFT));
    return true;
}

bool CUICoopTradeWnd::OnItemDbClick(CUICellItem* itm)
{
    ToggleItems(itm, pInput->iGetAsyncKeyState(DIK_LSHIFT) || pInput->iGetAsyncKeyState(DIK_RSHIFT));
    return true;
}

bool CUICoopTradeWnd::OnItemSelected(CUICellItem* itm)
{
    itm->ColorizeItems({m_our_bag, m_our_offer_list, m_others_bag, m_others_offer_list});
    return false;
}

bool CUICoopTradeWnd::OnItemRButtonClick(CUICellItem* itm)
{
    ActivatePropertiesBox(itm);
    return false;
}

void CUICoopTradeWnd::ActivatePropertiesBox(CUICellItem* itm)
{
    CUIDragDropListEx* owner = itm->OwnerList();
    if (owner != m_our_bag && owner != m_our_offer_list)
        return;
    m_props_item = itm;
    m_props->RemoveAll();
    m_props->AddItem(owner == m_our_bag ? (itm->ChildsCount() ? "Offer one" : "Offer") : (itm->ChildsCount() ? "Take back one" : "Take back"), nullptr, INVENTORY_MOVE_ACTION);
    if (itm->ChildsCount())
        m_props->AddItem(owner == m_our_bag ? "Offer stack" : "Take back stack", (void*)33, INVENTORY_MOVE_ACTION);
    m_props->AutoUpdateSize();
    m_props->BringAllToTop();
    Fvector2 cursor_pos;
    Frect vis_rect;
    GetAbsoluteRect(vis_rect);
    cursor_pos = GetUICursor()->GetCursorPosition();
    cursor_pos.sub(vis_rect.lt);
    m_props->Show(vis_rect, cursor_pos);
}

void CUICoopTradeWnd::SendMessage(CUIWindow* pWnd, s16 msg, void* pData)
{
    if (pWnd == m_accept_btn && msg == BUTTON_CLICKED)
        coop_trade_send_accept(!m_acc_mine);
    else if (pWnd == m_leave_btn && msg == BUTTON_CLICKED)
        Game().StartStopMenu(this, true);
    else if (pWnd == m_money_edit && (msg == EDIT_TEXT_CHANGED || msg == EDIT_TEXT_COMMIT))
    {
        u32 v = u32(_min(atoll(m_money_edit->GetText()), 999999999ll));
        const u32 have = Actor() ? Actor()->get_money() : 0;
        if (v > have)
        {
            v = have;
            m_money_edit->SetText(std::to_string(v).c_str());
        }
        if (v != m_my_money)
        {
            m_my_money = v;
            SendOffer();
        }
    }
    else if (pWnd == m_props && msg == PROPERTY_CLICKED && m_props->GetClickedItem())
    {
        if (m_props->GetClickedItem()->GetTAG() == INVENTORY_MOVE_ACTION)
            ToggleItems(m_props_item, m_props->GetClickedItem()->GetData() == (void*)33);
        m_props_item = nullptr;
    }
    inherited::SendMessage(pWnd, msg, pData);
}

bool CUICoopTradeWnd::OnKeyboard(int dik, EUIMessages keyboard_action)
{
    if (keyboard_action == WINDOW_KEY_PRESSED)
    {
        if (m_props->GetVisible())
            m_props->OnKeyboard(dik, keyboard_action);
        if (dik == DIK_ESCAPE || is_binded(kUSE, dik) || is_binded(kINVENTORY, dik))
        {
            Game().StartStopMenu(this, true);
            return true;
        }
    }
    return inherited::OnKeyboard(dik, keyboard_action);
}

bool CUICoopTradeWnd::OnMouse(float x, float y, EUIMessages mouse_action)
{
    if (mouse_action == WINDOW_RBUTTON_DOWN && m_props->IsShown())
    {
        m_props->Hide();
        return true;
    }
    CUIWindow::OnMouse(x, y, mouse_action);
    return true;
}

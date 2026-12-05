#include "stdafx.h"
#include "string_table.h"

#include "ui/xrUIXmlParser.h"
#include "xr_level_controller.h"
#include "MainMenu.h"

STRING_TABLE_DATA* CStringTable::pData{};
BOOL CStringTable::WriteErrorsToLog{};
extern const xr_token* GetLanguagesToken();

CStringTable::CStringTable() { Init(); }

void CStringTable::Destroy() { xr_delete(pData); }

shared_str CStringTable::GetLanguage() { return pData->m_sLanguage; }

void CStringTable::Init()
{
    if (pData)
        return;

    pData = xr_new<STRING_TABLE_DATA>();

    //имя языка, если не задано (NULL), то первый <text> в <string> в XML
    SetLanguage();

    LPCSTR S = pSettings->r_string("string_table", "files");
    if (S && S[0])
    {
        string128 xml_file;
        int count = _GetItemCount(S);
        for (int it = 0; it < count; ++it)
        {
            _GetItem(S, it, xml_file);
            Load(xml_file);
        }
    }

    if (pSettings->section_exist("string_table_files"))
    {
        CInifile::Sect& files = pSettings->r_section("string_table_files");
        for (const auto& i : files.Ordered_Data)
            Load(i.first.c_str());
    }

    // COOP: the co-op mod's own text (text\<language>\coop_strings.xml). The game has no Ukrainian text: with the game in
    // Russian on a Ukrainian Windows, text\rus\coop_strings_ukr.xml replaces it. A language without the file keeps the ids.
    // This game has one language slot ("eng"): its Russian locale archive puts Russian text into text\eng. So the game is
    // in Russian when most of its own text is Cyrillic - then the co-op text comes from text\rus.
    shared_str lang = pData->m_sLanguage;
    if (!xr_strcmp(lang, "eng"))
    {
        u32 total = 0, cyr = 0;
        for (const auto& [id, text] : pData->m_StringTable)
        {
            bool any = false, c = false;
            for (const u8* t = (const u8*)text.c_str(); t && *t; ++t)
            {
                if (*t >= 0xC0) // windows-1251 Cyrillic letters (А..я)
                    c = true;
                if ((*t >= 'A' && *t <= 'Z') || (*t >= 'a' && *t <= 'z') || *t >= 0xC0)
                    any = true;
            }
            total += any;
            cyr += c;
        }
        // (-coop_lang_rus / -coop_lang_ukr: as if the game were in Russian - to test the co-op Russian / Ukrainian text)
        if ((total && cyr * 2 > total) || strstr(Core.Params, "-coop_lang_rus") || strstr(Core.Params, "-coop_lang_ukr"))
            lang = "rus";
        Msg("* COOP: game text %u of %u entries Cyrillic - co-op text in [%s]", cyr, total, lang.c_str());
    }
    auto load_if_there = [&](LPCSTR file) {
        string_path rel, full;
        xr_sprintf(rel, "%s\\%s\\%s.xml", STRING_TABLE_PATH, lang.c_str(), file);
        if (!FS.exist(full, CONFIG_PATH, rel))
            return;
        const shared_str game_lang = pData->m_sLanguage;
        pData->m_sLanguage = lang; // Load reads text\<m_sLanguage>
        Load(file);
        pData->m_sLanguage = game_lang;
    };
    load_if_there("coop_strings");
    // (-coop_lang_ukr: the same on any Windows - to test the Ukrainian text)
    if (!xr_strcmp(lang, "rus") && (PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_UKRAINIAN || strstr(Core.Params, "-coop_lang_ukr")))
        load_if_there("coop_strings_ukr");
}

void CStringTable::Load(LPCSTR xml_file)
{
    CUIXml uiXml;
    string_path xml_file_full;
    strconcat(sizeof(xml_file_full), xml_file_full, xml_file, ".xml");
    string_path _s;
    strconcat(sizeof(_s), _s, STRING_TABLE_PATH, "\\", *(pData->m_sLanguage));

    bool xml_result = uiXml.Init(CONFIG_PATH, _s, xml_file_full);
    if (!xml_result)
        Debug.fatal(DEBUG_INFO, "string table xml file not found %s, for language %s", xml_file_full, *(pData->m_sLanguage));

    //общий список всех записей таблицы в файле
    int string_num = uiXml.GetNodesNum(uiXml.GetRoot(), "string");

    for (int i = 0; i < string_num; ++i)
    {
        LPCSTR string_name = uiXml.ReadAttrib(uiXml.GetRoot(), "string", i, "id", NULL);

        if (WriteErrorsToLog && pData->m_StringTable.contains(string_name))
            Msg("!![%s] duplicate string table id: [%s]", __FUNCTION__, string_name);

        LPCSTR string_text = uiXml.Read(uiXml.GetRoot(), "string:text", i, NULL);

        VERIFY3(string_text, "string table entry does not has a text", string_name);

        STRING_VALUE str_val = ParseLine(string_text, string_name, true);

        pData->m_StringTable[string_name] = str_val;
    }
}

void CStringTable::ReloadLanguage()
{
    if (!strcmp(GetLanguagesToken()->name, pData->m_sLanguage.c_str()))
        return;

    Destroy();
    Init();

    if (g_pGamePersistent && MainMenu() && MainMenu()->IsActive())
    {
        MainMenu()->Activate(FALSE);
        MainMenu()->Activate(TRUE);
    }
}

void CStringTable::SetLanguage() { pData->m_sLanguage = GetLanguagesToken()->name; }

void CStringTable::ReparseKeyBindings()
{
    if (!pData)
        return;

    for (const auto& [key, val] : pData->m_string_key_binding)
        pData->m_StringTable[key] = ParseLine(val.c_str(), key.c_str(), false);
}

STRING_VALUE CStringTable::ParseLine(LPCSTR str, LPCSTR skey, bool bFirst)
{
    //	LPCSTR str = "1 $$action_left$$ 2 $$action_right$$ 3 $$action_left$$ 4";
    xr_string res;
    int k = 0;
    const char* b;
#define ACTION_STR "$$ACTION_"

    //.	int LEN				= (int)xr_strlen(ACTION_STR);
#define LEN 9

    string256 buff;
    string256 srcbuff;
    bool b_hit = false;

    while ((b = strstr(str + k, ACTION_STR)) != 0)
    {
        buff[0] = 0;
        srcbuff[0] = 0;
        res.append(str + k, b - str - k);
        const char* e = strstr(b + LEN, "$$");

        int len = (int)(e - b - LEN);

        strncpy_s(srcbuff, b + LEN, len);
        srcbuff[len] = 0;
        GetActionAllBinding(srcbuff, buff, sizeof(buff));
        res.append(buff, xr_strlen(buff));

        k = (int)(b - str);
        k += len;
        k += LEN;
        k += 2;
        b_hit = true;
    };

    if (k < (int)xr_strlen(str))
    {
        res.append(str + k);
    }

    if (b_hit && bFirst)
        pData->m_string_key_binding[skey] = str;

    return STRING_VALUE(res.c_str());
}

STRING_VALUE CStringTable::translate(const STRING_ID& str_id) const
{
    VERIFY(pData);

    STRING_VALUE res = pData->m_StringTable[str_id];

    if (!res)
    {
        if (WriteErrorsToLog && *str_id != nullptr && xr_strlen(*str_id) > 0)
            Msg("!![%s] [%s] has no entry!", __FUNCTION__, *str_id);
        return str_id;
    }

    return res;
}

#include "i18n.h"
#include "log.h"
#include <coreinit/mcp.h>
#include <coreinit/userconfig.h>
#include <cstring>

namespace {
    // Values stored by the system in "cafe.language"
    enum : uint32_t { JA, EN, FR, DE, IT, ES, ZH_HANS, KO, NL, PT, RU, ZH_HANT };

    struct Language {
        const char *code;
        uint32_t system;
        bool americas; // the system stores one value per language; the console region tells the variants apart
        const char *text[3];
    };

    constexpr Language LANGUAGES[] = {
            {"en-US", EN, true, {"Allow control from the PC", "PC connected", "the key is missing on the SD card. The bridge stays off."}},
            {"en-GB", EN, false, {"Allow control from the PC", "PC connected", "the key is missing on the SD card. The bridge stays off."}},
            {"fr-CA", FR, true, {"Autoriser le contrôle depuis le PC", "PC connecté", "la clé est absente de la carte SD. Le pont reste désactivé."}},
            {"fr-FR", FR, false, {"Autoriser le contrôle depuis le PC", "PC connecté", "la clé est absente de la carte SD. Le pont reste désactivé."}},
            {"de", DE, false, {"Steuerung vom PC erlauben", "PC verbunden", "Der Schlüssel fehlt auf der SD-Karte. Die Verbindung bleibt aus."}},
            {"it", IT, false, {"Consenti il controllo dal PC", "PC connesso", "manca la chiave sulla scheda SD. Il collegamento resta disattivato."}},
            {"nl", NL, false, {"Bediening vanaf de pc toestaan", "Pc verbonden", "de sleutel ontbreekt op de SD-kaart. De verbinding blijft uit."}},
            {"pt-BR", PT, true, {"Permitir controle pelo PC", "PC conectado", "falta a chave no cartão SD. A ponte continua desligada."}},
            {"pt-PT", PT, false, {"Permitir controlo a partir do PC", "PC ligado", "falta a chave no cartão SD. A ponte continua desligada."}},
            {"ru", RU, false, {"Разрешить управление с ПК", "ПК подключён", "на SD-карте нет ключа. Связь остаётся выключенной."}},
            {"es-419", ES, true, {"Permitir control desde la PC", "PC conectada", "falta la clave en la tarjeta SD. El puente queda apagado."}},
            {"es-ES", ES, false, {"Permitir control desde el PC", "PC conectado", "falta la clave en la tarjeta SD. El puente queda apagado."}},
            {"ja", JA, false, {"PCからの操作を許可", "PCが接続されました", "SDカードにキーがありません。接続機能はオフのままです。"}},
    };
    const Language *volatile sLanguage = &LANGUAGES[0];

    uint32_t systemLanguage() {
        uint32_t value = EN;
        UCHandle h     = UCOpen();
        if (h < 0) return value;
        alignas(0x40) UCSysConfig cfg = {};
        strcpy(cfg.name, "cafe.language");
        cfg.access   = 0x777;
        cfg.dataType = UC_DATATYPE_UNSIGNED_INT;
        cfg.dataSize = sizeof(value);
        cfg.data     = &value;
        UCError e    = UCReadSysConfig(h, 1, &cfg);
        UCClose(h);
        if (e != UC_ERROR_OK || cfg.error != UC_ERROR_OK) {
            LOG("ERROR: could not read the console language (%d)", (int) (e != UC_ERROR_OK ? e : cfg.error));
            return EN;
        }
        return value;
    }

    bool isAmericas() {
        MCPSystemVersion v = {};
        int h              = MCP_Open();
        if (h < 0) return true;
        MCPError e = MCP_GetSystemVersion(h, &v);
        MCP_Close(h);
        return e != 0 || v.region == 'U';
    }
} // namespace

void languageRefresh() {
    uint32_t system      = systemLanguage();
    bool americas        = isAmericas();
    const Language *best = nullptr;
    for (auto &l : LANGUAGES) {
        if (l.system != system) continue;
        if (!best || l.americas == americas) best = &l;
    }
    if (!best) best = &LANGUAGES[americas ? 0 : 1]; // Chinese and Korean are not translated yet
    if (best != sLanguage) LOG("console language: %s", best->code);
    sLanguage = best;
}

const char *languageCode() { return sLanguage->code; }
const char *msg(Msg m) { return sLanguage->text[(int) m]; }

const char *localizedName(const ACPMetaXml *m) {
    const char *own = m->longname_en;
    switch (sLanguage->system) {
        case JA: own = m->longname_ja; break;
        case FR: own = m->longname_fr; break;
        case DE: own = m->longname_de; break;
        case IT: own = m->longname_it; break;
        case ES: own = m->longname_es; break;
        case NL: own = m->longname_nl; break;
        case PT: own = m->longname_pt; break;
        case RU: own = m->longname_ru; break;
        default: break;
    }
    for (const char *n : {own, m->longname_en, m->longname_ja, m->longname_fr, m->longname_de, m->longname_es, m->longname_it, m->longname_nl, m->longname_pt, m->longname_ru}) {
        if (n[0]) return n;
    }
    return "";
}

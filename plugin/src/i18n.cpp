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
        const char *text[(int) Msg::Count];
    };

    constexpr Language LANGUAGES[] = {
            {"en-US", EN, true, {"PC access", "Off", "View only", "View and control", "Pause control when unused for", "Never",
                 "PC connected", "the key is missing on the SD card. The bridge stays off.",
                 "Update the plugin from the PC? Hold L, R and + to accept",
                 "The PC wants control. Hold L, R and + to allow it",
                 "Plugin updated. Restart to use it",
                 "Control allowed"}},
            {"en-GB", EN, false, {"PC access", "Off", "View only", "View and control", "Pause control when unused for", "Never",
                 "PC connected", "the key is missing on the SD card. The bridge stays off.",
                 "Update the plugin from the PC? Hold L, R and + to accept",
                 "The PC wants control. Hold L, R and + to allow it",
                 "Plugin updated. Restart to use it",
                 "Control allowed"}},
            {"fr-CA", FR, true, {"Accès depuis le PC", "Désactivé", "Affichage seul", "Affichage et contrôle", "Suspendre le contrôle si inutilisé pendant", "Jamais",
                 "PC connecté", "la clé est absente de la carte SD. Le pont reste désactivé.",
                 "Mettre à jour le plugin depuis le PC ? Maintenez L, R et + pour accepter",
                 "Le PC demande le contrôle. Maintenez L, R et + pour l'autoriser",
                 "Plugin mis à jour. Redémarrez pour l'utiliser",
                 "Contrôle autorisé"}},
            {"fr-FR", FR, false, {"Accès depuis le PC", "Désactivé", "Affichage seul", "Affichage et contrôle", "Suspendre le contrôle si inutilisé pendant", "Jamais",
                 "PC connecté", "la clé est absente de la carte SD. Le pont reste désactivé.",
                 "Mettre à jour le plugin depuis le PC ? Maintenez L, R et + pour accepter",
                 "Le PC demande le contrôle. Maintenez L, R et + pour l'autoriser",
                 "Plugin mis à jour. Redémarrez pour l'utiliser",
                 "Contrôle autorisé"}},
            {"de", DE, false, {"Zugriff vom PC", "Aus", "Nur ansehen", "Ansehen und steuern", "Steuerung pausieren ohne Nutzung nach", "Nie",
                 "PC verbunden", "Der Schlüssel fehlt auf der SD-Karte. Die Verbindung bleibt aus.",
                 "Plugin vom PC aktualisieren? Zum Bestätigen L, R und + gedrückt halten",
                 "Der PC möchte steuern. Zum Erlauben L, R und + gedrückt halten",
                 "Plugin aktualisiert. Zum Verwenden neu starten",
                 "Steuerung erlaubt"}},
            {"it", IT, false, {"Accesso dal PC", "Disattivato", "Sola visualizzazione", "Visualizzazione e controllo", "Sospendi il controllo se inutilizzato per", "Mai",
                 "PC connesso", "manca la chiave sulla scheda SD. Il collegamento resta disattivato.",
                 "Aggiornare il plugin dal PC? Tieni premuti L, R e + per accettare",
                 "Il PC chiede il controllo. Tieni premuti L, R e + per consentirlo",
                 "Plugin aggiornato. Riavvia per usarlo",
                 "Controllo consentito"}},
            {"nl", NL, false, {"Toegang vanaf de pc", "Uit", "Alleen kijken", "Kijken en bedienen", "Bediening pauzeren bij geen gebruik na", "Nooit",
                 "Pc verbonden", "de sleutel ontbreekt op de SD-kaart. De verbinding blijft uit.",
                 "Plugin bijwerken vanaf de pc? Houd L, R en + ingedrukt om te accepteren",
                 "De pc vraagt om bediening. Houd L, R en + ingedrukt om dit toe te staan",
                 "Plugin bijgewerkt. Start opnieuw op om hem te gebruiken",
                 "Bediening toegestaan"}},
            {"pt-BR", PT, true, {"Acesso pelo PC", "Desligado", "Somente visualização", "Visualização e controle", "Pausar o controle sem uso após", "Nunca",
                 "PC conectado", "falta a chave no cartão SD. A ponte continua desligada.",
                 "Atualizar o plugin pelo PC? Segure L, R e + para aceitar",
                 "O PC pede o controle. Segure L, R e + para permitir",
                 "Plugin atualizado. Reinicie para usar",
                 "Controle permitido"}},
            {"pt-PT", PT, false, {"Acesso a partir do PC", "Desligado", "Só visualização", "Visualização e controlo", "Pausar o controlo sem utilização após", "Nunca",
                 "PC ligado", "falta a chave no cartão SD. A ponte continua desligada.",
                 "Atualizar o plugin a partir do PC? Mantém L, R e + premidos para aceitar",
                 "O PC pede o controlo. Mantém L, R e + premidos para permitir",
                 "Plugin atualizado. Reinicia para o utilizar",
                 "Controlo permitido"}},
            {"ru", RU, false, {"Доступ с ПК", "Выключен", "Только просмотр", "Просмотр и управление", "Приостанавливать управление без использования через", "Никогда",
                 "ПК подключён", "на SD-карте нет ключа. Связь остаётся выключенной.",
                 "Обновить плагин с ПК? Удерживайте L, R и +, чтобы принять",
                 "ПК запрашивает управление. Удерживайте L, R и +, чтобы разрешить",
                 "Плагин обновлён. Перезапустите консоль",
                 "Управление разрешено"}},
            {"es-419", ES, true, {"Acceso desde la PC", "Apagado", "Solo mirar", "Mirar y controlar", "Pausar el control sin uso tras", "Nunca",
                 "PC conectada", "falta la clave en la tarjeta SD. El puente queda apagado.",
                 "¿Actualizar el plugin desde la PC? Mantén presionados L, R y + para aceptar",
                 "La PC pide el control. Mantén presionados L, R y + para permitirlo",
                 "Plugin actualizado. Reinicia para usarlo",
                 "Control permitido"}},
            {"es-ES", ES, false, {"Acceso desde el PC", "Apagado", "Solo mirar", "Mirar y controlar", "Pausar el control sin uso tras", "Nunca",
                 "PC conectado", "falta la clave en la tarjeta SD. El puente queda apagado.",
                 "¿Actualizar el plugin desde el PC? Mantén pulsados L, R y + para aceptar",
                 "El PC pide el control. Mantén pulsados L, R y + para permitirlo",
                 "Plugin actualizado. Reinicia para usarlo",
                 "Control permitido"}},
            {"ja", JA, false, {"PCからのアクセス", "オフ", "表示のみ", "表示と操作", "未使用時に操作を一時停止", "しない",
                 "PCが接続されました", "SDカードにキーがありません。接続機能はオフのままです。",
                 "PCからプラグインを更新しますか？L・R・+を長押しで許可",
                 "PCが操作を求めています。L・R・+を長押しで許可",
                 "プラグインを更新しました。再起動すると有効になります",
                 "操作を許可しました"}},
    };
    constexpr bool complete() {
        for (auto &l : LANGUAGES) {
            for (auto *t : l.text) {
                if (!t) return false;
            }
        }
        return true;
    }
    static_assert(complete(), "a text is missing");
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

#include "app/bloknet_ui.h"

#include "app/app_paths.h"
#include "render/crt_style.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace giga {

namespace {

constexpr std::size_t kMaxTsvBytes = 4u * 1024u * 1024u;
constexpr std::uint32_t kLiveSamosborOpId = 7001u;
constexpr std::uint32_t kLiveSamosborReplyId = 7002u;
constexpr std::uint32_t kLivePowerOpId = 7010u;
constexpr std::uint32_t kLivePowerReplyId = 7011u;
constexpr std::uint32_t kLiveWaterOpId = 7020u;
constexpr std::uint32_t kLiveWaterReplyId = 7021u;
constexpr std::uint32_t kLiveChronicleOpId = 7030u;

const char* board_code(BloknetBoard b) {
    switch (b) {
    case BloknetBoard::Bred:       return "/b/";
    case BloknetBoard::Samosbor:   return "/sam/";
    case BloknetBoard::Liquidator: return "/liq/";
    case BloknetBoard::Trade:      return "/trd/";
    case BloknetBoard::Zhek:       return "/zhek/";
    case BloknetBoard::All:
    case BloknetBoard::Count:      break;
    }
    return "/all/";
}

const char* board_tab_label(BloknetBoard b) {
    switch (b) {
    case BloknetBoard::Bred:       return "[ /b/ БРЕД ]";
    case BloknetBoard::Samosbor:   return "[ /sam/ САМОСБОР ]";
    case BloknetBoard::Liquidator: return "[ /liq/ ЛИКВИДАТОРЫ ]";
    case BloknetBoard::Trade:      return "[ /trd/ БАРАХОЛКА ]";
    case BloknetBoard::Zhek:       return "[ /zhek/ ЖЭК ]";
    case BloknetBoard::All:        return "[ ВСЕ ]";
    case BloknetBoard::Count:      break;
    }
    return "[ ВСЕ ]";
}

BloknetBoard parse_board(std::string_view code) {
    if (code == "/b/") return BloknetBoard::Bred;
    if (code == "/sam/") return BloknetBoard::Samosbor;
    if (code == "/liq/") return BloknetBoard::Liquidator;
    if (code == "/trd/") return BloknetBoard::Trade;
    if (code == "/zhek/") return BloknetBoard::Zhek;
    return BloknetBoard::Bred;
}

std::string trim_copy(std::string_view sv) {
    std::size_t b = 0;
    while (b < sv.size() && (sv[b] == ' ' || sv[b] == '\t' || sv[b] == '\r' || sv[b] == '\n'))
        ++b;
    std::size_t e = sv.size();
    while (e > b && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\r' || sv[e - 1] == '\n'))
        --e;
    return std::string(sv.substr(b, e - b));
}

std::string unescape_body(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == 'n') {
            out.push_back('\n');
            ++i;
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

std::uint32_t parse_u32(std::string_view sv) {
    if (sv.empty()) return 0u;
    std::string tmp(sv);
    char* end = nullptr;
    const unsigned long v = std::strtoul(tmp.c_str(), &end, 10);
    if (end == tmp.c_str()) return 0u;
    return static_cast<std::uint32_t>(v);
}

std::string format_floor_tag(int floor) {
    char buf[24];
    if (floor < 0)
        std::snprintf(buf, sizeof buf, "ЭТ-%d", floor);
    else
        std::snprintf(buf, sizeof buf, "ЭТ-%02d", floor);
    return std::string(buf);
}

bool read_file_utf8(const std::string& utf8Path, std::string& out) {
    std::FILE* fp = app::fopen_utf8(utf8Path, "rb");
    if (!fp) return false;
    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    const long sz = std::ftell(fp);
    if (sz <= 0 || static_cast<std::size_t>(sz) > kMaxTsvBytes) {
        std::fclose(fp);
        return false;
    }
    if (std::fseek(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return false;
    }
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t rd = std::fread(out.data(), 1, out.size(), fp);
    std::fclose(fp);
    if (rd != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

bool load_tsv_text(std::string& out) {
    if (const char* base = SDL_GetBasePath(); base && *base != '\0') {
        std::string root(base);
        if (root.back() != '/' && root.back() != '\\') root.push_back('/');
        const char* bundled[] = {
            "assets/lore/bloknet_board.tsv",
            "../Resources/assets/lore/bloknet_board.tsv",
            "../assets/lore/bloknet_board.tsv",
            "../../assets/lore/bloknet_board.tsv",
            "../../../assets/lore/bloknet_board.tsv",
        };
        for (const char* rel : bundled) {
            if (read_file_utf8(root + rel, out)) return true;
        }
    }
    const char* relBundled[] = {
        "assets/lore/bloknet_board.tsv",
        "../assets/lore/bloknet_board.tsv",
        "../../assets/lore/bloknet_board.tsv",
    };
    for (const char* rel : relBundled) {
        if (read_file_utf8(rel, out)) return true;
    }
    return false;
}

void parse_tsv_posts(std::string_view text, BloknetUiState& state) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu &&
        static_cast<unsigned char>(text[2]) == 0xBFu) {
        text.remove_prefix(3);
    }

    std::size_t pos = 0;
    bool firstLine = true;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? text.substr(pos)
                                    : text.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? text.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (firstLine) {
            firstLine = false;
            if (line.starts_with("board\t")) continue;
        }

        std::string_view cols[7];
        std::size_t cPos = 0;
        int colCount = 0;
        while (colCount < 6) {
            const std::size_t tab = line.find('\t', cPos);
            if (tab == std::string_view::npos) break;
            cols[colCount++] = line.substr(cPos, tab - cPos);
            cPos = tab + 1;
        }
        cols[colCount++] = (cPos <= line.size()) ? line.substr(cPos) : std::string_view{};
        if (colCount < 7) continue;

        BloknetPost post{};
        post.board = parse_board(cols[0]);
        post.id = parse_u32(cols[1]);
        post.parentId = parse_u32(cols[2]);
        post.floorTag = std::string(cols[3]);
        post.authorTag = std::string(cols[4]);
        post.title = std::string(cols[5]);
        post.body = unescape_body(cols[6]);
        if (post.id == 0u || post.body.empty()) continue;

        if (post.id >= state.nextLocalId) state.nextLocalId = post.id + 1u;
        state.archivePosts.push_back(std::move(post));
    }
}

void seed_fallback_posts(BloknetUiState& state) {
    BloknetPost p1{};
    p1.id = 8001u;
    p1.parentId = 0u;
    p1.board = BloknetBoard::Samosbor;
    p1.floorTag = "УЗЕЛ";
    p1.authorTag = "Дежурный узла";
    p1.title = "Резервный канал: архив блока недоступен";
    p1.body = "Связь с магистральным хранилищем борды оборвана.\n"
              "Локальный буфер принимает сообщения в пределах текущей смены.\n"
              "Следите за сиреной и держите задвижки гермодверей закрытыми.";
    state.archivePosts.push_back(std::move(p1));

    BloknetPost p2{};
    p2.id = 8002u;
    p2.parentId = 8001u;
    p2.board = BloknetBoard::Samosbor;
    p2.floorTag = "ЭТ-04";
    p2.authorTag = "Анон";
    p2.body = ">>8001\nОпять кабель на лестнице перебили. ЖЭК, чините линию!";
    state.archivePosts.push_back(std::move(p2));

    BloknetPost p3{};
    p3.id = 8003u;
    p3.parentId = 0u;
    p3.board = BloknetBoard::Bred;
    p3.floorTag = "ЭТ-06";
    p3.authorTag = "Анон";
    p3.title = "Кто не спит на вахте — отмечаемся";
    p3.body = "Пищеконцентрат кончился, лампа в коридоре трещит.\n"
              "Если у кого есть лишний фильтр или спички — пишите в ветку.";
    state.archivePosts.push_back(std::move(p3));

    if (state.nextLocalId <= 8003u) state.nextLocalId = 8004u;
}

void append_live_posts(const BloknetLiveSnap& snap, std::vector<BloknetPost>& out) {
    const std::string flTag = format_floor_tag(snap.floor);

    if (snap.samosborActive || snap.samosborWarning || snap.samosborAftermath) {
        BloknetPost op{};
        op.id = kLiveSamosborOpId;
        op.parentId = 0u;
        op.board = BloknetBoard::Samosbor;
        op.floorTag = flTag;
        op.authorTag = "Служба оповещения";
        op.pinned = true;
        op.liveSynth = true;

        BloknetPost rep{};
        rep.id = kLiveSamosborReplyId;
        rep.parentId = kLiveSamosborOpId;
        rep.board = BloknetBoard::Samosbor;
        rep.floorTag = flTag;
        rep.liveSynth = true;

        if (snap.samosborActive) {
            op.title = "ТРЕВОГА: САМОСБОР В КОРИДОРЕ";
            op.body = !snap.samosborAlarmText.empty()
                          ? snap.samosborAlarmText +
                                "\nНемедленно заприте гермодвери. Выход в общий пролёт смертелен."
                          : "Зафиксирована активная волна Самосбора на этаже " +
                                std::to_string(snap.floor) +
                                ".\nФиолетовый туман в пролёте, запах сырого мяса. Всем за гермодвери!";
            rep.authorTag = "Анон [" + flTag + "]";
            rep.body = ">>7001\nЗадвижку до упора, щели заткните мокрой тряпкой. "
                       "Кто стучится снаружи — НЕ ОТКРЫВАЙТЕ, это уже не соседи.";
        } else if (snap.samosborWarning) {
            op.title = "ВНИМАНИЕ: СИРЕНА САМОСБОРА";
            op.body = !snap.samosborAlarmText.empty()
                          ? snap.samosborAlarmText +
                                "\nЗавершайте дела в коридоре и уходите в закрытые ячейки."
                          : "Включён сигнал тревоги на этаже " +
                                std::to_string(snap.floor) +
                                ".\nДатчики уходят в красное. Остаются секунды до захода волны.";
            rep.authorTag = "Анон [Коридор]";
            rep.body = ">>7001\nСвет заморгал, из шахты потянуло холодом. "
                       "Бегом к ближайшей жилой двери или в медпункт!";
        } else {
            char head[96];
            std::snprintf(head, sizeof head, "ОТБОЙ: ПОСЛЕДСТВИЯ ВОЛНЫ #%u",
                          static_cast<unsigned>(snap.samosborCount));
            op.title = head;
            op.body = !snap.samosborAlarmText.empty()
                          ? snap.samosborAlarmText +
                                "\nСлизь и наросты не трогать голыми руками. Ожидайте обход ликвидаторов."
                          : "Волна спала, но воздух в пролётах ещё тяжёлый.\n"
                            "Проверяйте коридор перед выходом и отмечайте пропавших в сводке.";
            rep.authorTag = "Ликвидатор-дежурный";
            rep.body = ">>7001\nЕсли за дверью слышите знакомый голос без стука — "
                       "держите засов закрытым ещё пару минут.";
        }
        out.push_back(std::move(op));
        out.push_back(std::move(rep));
    }

    if (snap.powerOutages > 0u) {
        BloknetPost op{};
        op.id = kLivePowerOpId;
        op.parentId = 0u;
        op.board = BloknetBoard::Zhek;
        op.floorTag = flTag;
        op.authorTag = "Анон [" + flTag + "]";
        op.title = "Кто вырубил щиток? Сидим без света!";
        char bodyBuf[256];
        std::snprintf(bodyBuf, sizeof bodyBuf,
                      "На этаже %d обесточено узлов: %u.\n"
                      "Лампы в пролёте погасли, плита холодная. "
                      "Кто опять дёрнул рубильник или перебил кабель в коридоре?",
                      snap.floor, static_cast<unsigned>(snap.powerOutages));
        op.body = bodyBuf;
        op.pinned = true;
        op.liveSynth = true;
        out.push_back(std::move(op));

        BloknetPost rep{};
        rep.id = kLivePowerReplyId;
        rep.parentId = kLivePowerOpId;
        rep.board = BloknetBoard::Zhek;
        rep.floorTag = "ЖЭК-09";
        rep.authorTag = "Слесарь ЖЭК";
        rep.body = ">>7010\nЗаявка принята в очередь. Рубильник на щитке проверьте сами, "
                   "свободных предохранителей на складе пока нет.";
        rep.liveSynth = true;
        out.push_back(std::move(rep));
    }

    if (snap.waterBreaches > 0u) {
        BloknetPost op{};
        op.id = kLiveWaterOpId;
        op.parentId = 0u;
        op.board = BloknetBoard::Zhek;
        op.floorTag = flTag;
        op.authorTag = "Анон [" + flTag + "]";
        op.title = "Прорыв трубы — заливает пролёт!";
        char bodyBuf[256];
        std::snprintf(bodyBuf, sizeof bodyBuf,
                      "В секторе этажа %d зафиксировано прорывов магистрали: %u.\n"
                      "Ржавая вода уже течёт под гермодвери, воняет сыростью и мазутом.",
                      snap.floor, static_cast<unsigned>(snap.waterBreaches));
        op.body = bodyBuf;
        op.pinned = true;
        op.liveSynth = true;
        out.push_back(std::move(op));

        BloknetPost rep{};
        rep.id = kLiveWaterReplyId;
        rep.parentId = kLiveWaterOpId;
        rep.board = BloknetBoard::Zhek;
        rep.floorTag = flTag;
        rep.authorTag = "Анон [Нижний блок]";
        rep.body = ">>7020\nУ нас уже с потолка капает на койки. "
                   "Перекройте кто-нибудь вентиль, ЖЭК трубку не берёт!";
        rep.liveSynth = true;
        out.push_back(std::move(rep));
    }

    const std::size_t nChron =
        std::min(snap.chronicleCount, BloknetLiveSnap::kMaxChronicleLines);
    std::vector<std::string_view> validLines;
    validLines.reserve(nChron);
    for (std::size_t i = 0; i < nChron; ++i) {
        if (!snap.chronicleLines[i].empty())
            validLines.push_back(snap.chronicleLines[i]);
    }
    if (!validLines.empty()) {
        BloknetPost op{};
        op.id = kLiveChronicleOpId;
        op.parentId = 0u;
        op.board = BloknetBoard::Bred;
        op.floorTag = flTag;
        op.authorTag = "Анон [Очевидец]";
        op.title = "Сводка блока: свежие происшествия на этаже";
        op.body = std::string(validLines[0]) +
                  "\nКто ещё видел, что творится в соседних пролётах? Кидайте сюда.";
        op.pinned = true;
        op.liveSynth = true;
        out.push_back(std::move(op));

        for (std::size_t i = 1; i < validLines.size(); ++i) {
            BloknetPost rep{};
            rep.id = kLiveChronicleOpId + static_cast<std::uint32_t>(i);
            rep.parentId = kLiveChronicleOpId;
            rep.board = BloknetBoard::Bred;
            rep.floorTag = flTag;
            rep.authorTag = "Анон";
            rep.body = ">>7030\n" + std::string(validLines[i]);
            rep.liveSynth = true;
            out.push_back(std::move(rep));
        }
    }
}

bool crt_button(const char* label, const ImVec4& accent,
                const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_Text, accent);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(2);
    return pressed;
}

void append_quote_to_input(BloknetUiState& state, std::uint32_t postId) {
    char tag[32];
    std::snprintf(tag, sizeof tag, ">>%u\n", static_cast<unsigned>(postId));
    const std::size_t curLen = std::strlen(state.bodyInput);
    const std::size_t tagLen = std::strlen(tag);
    if (curLen + tagLen + 1 >= sizeof(state.bodyInput)) return;
    if (curLen > 0 && state.bodyInput[curLen - 1] != '\n') {
        if (curLen + tagLen + 2 >= sizeof(state.bodyInput)) return;
        state.bodyInput[curLen] = '\n';
        std::memcpy(state.bodyInput + curLen + 1, tag, tagLen + 1);
    } else {
        std::memcpy(state.bodyInput + curLen, tag, tagLen + 1);
    }
    state.composeNewThread = false;
}

void render_post_body(std::string_view body) {
    std::size_t pos = 0;
    while (pos <= body.size()) {
        const std::size_t nl = body.find('\n', pos);
        const std::string_view line = (nl == std::string_view::npos)
                                          ? body.substr(pos)
                                          : body.substr(pos, nl - pos);
        if (!line.empty()) {
            const bool isRefQuote =
                line.size() >= 3 && line[0] == '>' && line[1] == '>' &&
                line[2] >= '0' && line[2] <= '9';
            const bool isGreenQuote = !isRefQuote && line[0] == '>';
            if (isRefQuote) {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                ImGui::TextWrapped("%.*s", static_cast<int>(line.size()), line.data());
                ImGui::PopStyleColor();
            } else if (isGreenQuote) {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphorDim);
                ImGui::TextWrapped("%.*s", static_cast<int>(line.size()), line.data());
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kText);
                ImGui::TextWrapped("%.*s", static_cast<int>(line.size()), line.data());
                ImGui::PopStyleColor();
            }
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
}

void render_post_card(const BloknetPost& post, bool isOp,
                      const BloknetLiveSnap& snap, BloknetUiState& state) {
    ImGui::PushID(static_cast<int>(post.id));
    if (!isOp) ImGui::Indent(16.0f);

    const ImVec4 idColor =
        (post.liveSynth && snap.samosborActive && post.board == BloknetBoard::Samosbor)
            ? crt::kDanger
            : (post.liveSynth ? crt::kAmber : crt::kPhosphor);

    ImGui::TextColored(idColor, "#%u", static_cast<unsigned>(post.id));
    ImGui::SameLine();
    ImGui::TextColored(crt::kPhosphorDim, "[%s]", board_code(post.board));
    ImGui::SameLine();
    ImGui::TextColored(post.userAuthored ? crt::kAmber : crt::kPhosphor, "%s",
                       post.authorTag.c_str());
    if (!post.floorTag.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(crt::kPhosphorDim, "[%s]", post.floorTag.c_str());
    }
    if (post.pinned) {
        ImGui::SameLine();
        ImGui::TextColored(snap.samosborActive && post.board == BloknetBoard::Samosbor
                               ? crt::kDanger
                               : crt::kAmber,
                           "[ЗАКРЕП]");
    }
    if (post.userAuthored) {
        ImGui::SameLine();
        ImGui::TextColored(crt::kAmber, "[ВАШ ПОСТ]");
    }
    ImGui::SameLine();
    char qBtn[32];
    std::snprintf(qBtn, sizeof qBtn, ">>%u##q", static_cast<unsigned>(post.id));
    if (crt_button(qBtn, crt::kPhosphorDim)) {
        append_quote_to_input(state, post.id);
    }

    if (isOp && !post.title.empty()) {
        const ImVec4 titleCol =
            (post.liveSynth && snap.samosborActive && post.board == BloknetBoard::Samosbor)
                ? crt::kDanger
                : crt::kAmber;
        ImGui::PushStyleColor(ImGuiCol_Text, titleCol);
        ImGui::TextWrapped("%s", post.title.c_str());
        ImGui::PopStyleColor();
    }

    render_post_body(post.body);

    if (!isOp) ImGui::Unindent(16.0f);
    ImGui::Separator();
    ImGui::PopID();
}

}

void bloknet_ensure_loaded(BloknetUiState& state) {
    if (state.loaded) return;
    state.loaded = true;
    state.archivePosts.clear();
    std::string raw;
    if (load_tsv_text(raw)) {
        parse_tsv_posts(raw, state);
        if (!state.archivePosts.empty()) {
            state.loadedFromDisk = true;
            return;
        }
    }
    state.loadedFromDisk = false;
    seed_fallback_posts(state);
}

void draw_bloknet_panel(BloknetUiState& state, const BloknetLiveSnap& snap) {
    bloknet_ensure_loaded(state);

    std::vector<BloknetPost> allPosts;
    allPosts.reserve(state.archivePosts.size() + state.sessionPosts.size() + 16u);
    append_live_posts(snap, allPosts);
    for (const BloknetPost& p : state.sessionPosts) allPosts.push_back(p);
    for (const BloknetPost& p : state.archivePosts) allPosts.push_back(p);

    const std::string flTag = format_floor_tag(snap.floor);
    ImGui::TextColored(crt::kPhosphor, "ХРУЩНЕТ :: ЛОКАЛЬНЫЙ ИНТРАНЕТ БЛОКА");
    ImGui::SameLine();
    ImGui::TextColored(crt::kPhosphorDim, "| УЗЕЛ %s | ПОСТОВ: %zu",
                       flTag.c_str(), allPosts.size());
    if (snap.samosborActive) {
        ImGui::SameLine();
        ImGui::TextColored(crt::kDanger, "| [!] САМОСБОР");
    } else if (snap.samosborWarning) {
        ImGui::SameLine();
        ImGui::TextColored(crt::kAmber, "| [!] СИРЕНА");
    } else if (snap.powerOutages > 0u || snap.waterBreaches > 0u) {
        ImGui::SameLine();
        ImGui::TextColored(crt::kAmber, "| АВАРИИ: ЭЛ %u / ВОДА %u",
                           static_cast<unsigned>(snap.powerOutages),
                           static_cast<unsigned>(snap.waterBreaches));
    }
    if (!state.loadedFromDisk) {
        ImGui::TextColored(crt::kAmber,
                           "АРХИВ УЗЛА НЕ НАЙДЕН — РЕЖИМ ЛОКАЛЬНОГО КЭША");
    }
    ImGui::Separator();

    const BloknetBoard kTabOrder[] = {
        BloknetBoard::Bred,
        BloknetBoard::Samosbor,
        BloknetBoard::Liquidator,
        BloknetBoard::Trade,
        BloknetBoard::Zhek,
        BloknetBoard::All,
    };
    for (std::size_t i = 0; i < sizeof(kTabOrder) / sizeof(kTabOrder[0]); ++i) {
        if (i > 0) ImGui::SameLine();
        const BloknetBoard b = kTabOrder[i];
        const bool active = (state.activeBoard == b);
        const ImVec4 col =
            active ? crt::kAmber
                   : ((b == BloknetBoard::Samosbor &&
                       (snap.samosborActive || snap.samosborWarning))
                          ? crt::kDanger
                          : crt::kPhosphor);
        if (crt_button(board_tab_label(b), col)) {
            state.activeBoard = b;
        }
    }
    ImGui::Separator();

    std::vector<const BloknetPost*> ops;
    ops.reserve(allPosts.size());
    for (const BloknetPost& p : allPosts) {
        if (p.parentId != 0u) continue;
        if (state.activeBoard != BloknetBoard::All && p.board != state.activeBoard)
            continue;
        ops.push_back(&p);
    }

    auto count_replies = [&](std::uint32_t opId) -> std::size_t {
        std::size_t c = 0;
        for (const BloknetPost& p : allPosts) {
            if (p.parentId == opId) ++c;
        }
        return c;
    };

    const BloknetPost* selectedOp = nullptr;
    for (const BloknetPost* op : ops) {
        if (op->id == state.selectedThreadId) {
            selectedOp = op;
            break;
        }
    }
    if (!selectedOp && !ops.empty()) {
        selectedOp = ops[0];
        state.selectedThreadId = selectedOp->id;
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float leftW = std::clamp(avail.x * 0.37f, std::min(320.0f, avail.x * 0.45f), 400.0f);

    if (ImGui::BeginChild("##bloknet_threads", ImVec2(leftW, 0.0f), true)) {
        if (crt_button(state.composeNewThread ? "[ ОТМЕНА НОВОГО ТРЕДА ]"
                                              : "[ + НОВЫЙ ТРЕД ]",
                       state.composeNewThread ? crt::kAmber : crt::kPhosphor,
                       ImVec2(-1.0f, 0.0f))) {
            state.composeNewThread = !state.composeNewThread;
            state.statusMsg.clear();
        }
        ImGui::Separator();

        if (ops.empty()) {
            ImGui::TextColored(crt::kPhosphorDim, "В этой ветке пока пусто.");
        } else {
            const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
            constexpr float kCardPadX = 8.0f;
            constexpr float kCardPadY = 5.0f;
            constexpr float kMetaGapY = 3.0f;
            const float textW = std::max(80.0f, availW - kCardPadX * 2.0f);
            const float lineH = ImGui::GetTextLineHeight();
            ImDrawList* dl = ImGui::GetWindowDrawList();

            for (const BloknetPost* op : ops) {
                ImGui::PushID(static_cast<int>(op->id));
                const bool isSel = (selectedOp != nullptr && op->id == selectedOp->id);
                const std::size_t nRep = count_replies(op->id);
                const char* title = op->title.empty() ? "(без темы)" : op->title.c_str();
                const ImVec2 titleSz = ImGui::CalcTextSize(title, nullptr, false, textW);
                const float cardH = kCardPadY + titleSz.y + kMetaGapY + lineH + kCardPadY;

                const ImVec2 cardStart = ImGui::GetCursorPos();
                const ImVec2 cardScreen = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##thr_card", isSel,
                                      ImGuiSelectableFlags_AllowOverlap,
                                      ImVec2(0.0f, cardH))) {
                    state.selectedThreadId = op->id;
                    state.composeNewThread = false;
                    state.statusMsg.clear();
                }
                const ImVec2 afterCard = ImGui::GetCursorPos();

                if (isSel) {
                    dl->AddRectFilled(
                        cardScreen,
                        ImVec2(cardScreen.x + 3.0f, cardScreen.y + cardH),
                        ImGui::GetColorU32(crt::kAmber));
                }

                const ImVec4 titleCol =
                    (op->liveSynth && snap.samosborActive &&
                     op->board == BloknetBoard::Samosbor)
                        ? crt::kDanger
                        : (isSel ? crt::kAmber
                                 : (op->pinned ? crt::kAmber : crt::kPhosphor));

                ImGui::SetCursorPos(ImVec2(cardStart.x + kCardPadX, cardStart.y + kCardPadY));
                ImGui::PushStyleColor(ImGuiCol_Text, titleCol);
                ImGui::PushTextWrapPos(cardStart.x + kCardPadX + textW);
                ImGui::TextUnformatted(title);
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();

                const float metaY = cardStart.y + kCardPadY + titleSz.y + kMetaGapY;
                char leftMeta[96];
                if (!op->floorTag.empty()) {
                    std::snprintf(leftMeta, sizeof leftMeta, "[ %s ]  [%s]",
                                  board_code(op->board), op->floorTag.c_str());
                } else {
                    std::snprintf(leftMeta, sizeof leftMeta, "[ %s ]",
                                  board_code(op->board));
                }

                const char* tagText = nullptr;
                ImVec4 tagCol = crt::kAmber;
                if (op->liveSynth && snap.samosborActive &&
                    op->board == BloknetBoard::Samosbor) {
                    tagText = "[ТРЕВОГА]";
                    tagCol = crt::kDanger;
                } else if (op->liveSynth && op->pinned) {
                    tagText = "[СВОДКА]";
                    tagCol = crt::kAmber;
                } else if (op->pinned) {
                    tagText = "[ЗАКРЕП]";
                    tagCol = crt::kAmber;
                } else if (op->userAuthored) {
                    tagText = "[ВАШ]";
                    tagCol = crt::kAmber;
                }

                ImGui::SetCursorPos(ImVec2(cardStart.x + kCardPadX, metaY));
                ImGui::TextColored(crt::kPhosphorDim, "%s", leftMeta);
                float curX = cardStart.x + kCardPadX + ImGui::CalcTextSize(leftMeta).x;
                if (tagText != nullptr) {
                    curX += 8.0f;
                    ImGui::SetCursorPos(ImVec2(curX, metaY));
                    ImGui::TextColored(tagCol, "%s", tagText);
                    curX += ImGui::CalcTextSize(tagText).x;
                }

                char repBuf[32];
                std::snprintf(repBuf, sizeof repBuf, "%zu отв.", nRep);
                const float repW = ImGui::CalcTextSize(repBuf).x;
                const float repX = std::max(curX + 8.0f, cardStart.x + kCardPadX + textW - repW);
                ImGui::SetCursorPos(ImVec2(repX, metaY));
                ImGui::TextColored(isSel ? crt::kAmber : crt::kPhosphorDim, "%s", repBuf);

                ImGui::SetCursorPos(afterCard);
                ImGui::Separator();
                ImGui::PopID();
            }
        }
    }
    ImGui::EndChild();

    ImGui::SameLine();

    if (ImGui::BeginChild("##bloknet_right", ImVec2(0.0f, 0.0f), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const float composerH = state.composeNewThread ? 176.0f : 146.0f;
        const float feedH = std::max(120.0f, ImGui::GetContentRegionAvail().y - composerH);

        if (ImGui::BeginChild("##bloknet_feed", ImVec2(0.0f, feedH), true)) {
            if (!selectedOp) {
                ImGui::TextColored(crt::kPhosphorDim,
                                   "Выберите тред слева или создайте новый.");
            } else {
                render_post_card(*selectedOp, true, snap, state);
                std::vector<const BloknetPost*> replies;
                for (const BloknetPost& p : allPosts) {
                    if (p.parentId == selectedOp->id) {
                        replies.push_back(&p);
                    }
                }
                std::sort(replies.begin(), replies.end(),
                          [](const BloknetPost* a, const BloknetPost* b) {
                              return a->id < b->id;
                          });
                for (const BloknetPost* rep : replies) {
                    render_post_card(*rep, false, snap, state);
                }
            }
        }
        ImGui::EndChild();

        if (ImGui::BeginChild("##bloknet_compose", ImVec2(0.0f, 0.0f), true)) {
            const BloknetBoard targetBoard =
                state.composeNewThread
                    ? (state.activeBoard == BloknetBoard::All ? BloknetBoard::Bred
                                                              : state.activeBoard)
                    : (selectedOp ? selectedOp->board : BloknetBoard::Bred);

            if (state.composeNewThread || !selectedOp) {
                ImGui::TextColored(crt::kAmber, "НОВЫЙ ТРЕД В %s (АНОНИМНО)",
                                   board_code(targetBoard));
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputTextWithHint("##bn_title", "Заголовок темы...",
                                         state.titleInput, sizeof state.titleInput);
            } else {
                ImGui::TextColored(crt::kPhosphor, "ОТВЕТ В ТРЕД #%u [%s]",
                                   static_cast<unsigned>(selectedOp->id),
                                   board_code(selectedOp->board));
            }

            const float inputH = state.composeNewThread ? 62.0f : 66.0f;
            ImGui::InputTextMultiline("##bn_body", state.bodyInput,
                                      sizeof state.bodyInput,
                                      ImVec2(-1.0f, inputH));

            if (crt_button("ОТПРАВИТЬ АНОНИМНО", crt::kPhosphor)) {
                const std::string body = trim_copy(state.bodyInput);
                const std::string title = trim_copy(state.titleInput);
                const bool makeThread = state.composeNewThread || !selectedOp;
                if (body.empty()) {
                    state.statusMsg = "Пустое сообщение не принято узлом.";
                } else if (makeThread && title.empty()) {
                    state.statusMsg = "Укажите заголовок нового треда.";
                } else {
                    BloknetPost np{};
                    np.id = state.nextLocalId++;
                    np.parentId = makeThread ? 0u : selectedOp->id;
                    np.board = targetBoard;
                    np.floorTag = flTag;
                    np.authorTag = "Анон [Терминал]";
                    np.title = makeThread ? title : std::string{};
                    np.body = body;
                    np.userAuthored = true;
                    const std::uint32_t newId = np.id;
                    const std::uint32_t jumpId = makeThread ? np.id : selectedOp->id;
                    state.sessionPosts.push_back(std::move(np));
                    state.selectedThreadId = jumpId;
                    state.composeNewThread = false;
                    state.titleInput[0] = '\0';
                    state.bodyInput[0] = '\0';
                    char msg[96];
                    std::snprintf(msg, sizeof msg, "Пост #%u отправлен в локальный узел.",
                                  static_cast<unsigned>(newId));
                    state.statusMsg = msg;
                }
            }
            if (!state.statusMsg.empty()) {
                ImGui::SameLine();
                ImGui::TextColored(crt::kAmber, "%s", state.statusMsg.c_str());
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void draw_bloknet_ui(bool* p_open, BloknetUiState& state,
                     const BloknetLiveSnap& snap) {
    if (!p_open || !*p_open) return;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float winW = std::max(640.0f, std::min(1080.0f, vp->WorkSize.x * 0.86f));
    const float winH = std::max(440.0f, std::min(740.0f, vp->WorkSize.y * 0.86f));
    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);

    if (ImGui::Begin("ХРУЩНЕТ :: БЛОК-БОРДА###bloknet_win", p_open,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoScrollWithMouse)) {
        draw_bloknet_panel(state, snap);
        if (!ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            *p_open = false;
        }
    }
    ImGui::End();
}

}

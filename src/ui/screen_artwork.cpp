// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/screen_artwork.hpp"

#include "platform/switch_sys.hpp"
#include "ui/i18n.hpp"
#include "util/fs.hpp"
#include "util/log.hpp"

#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

using i18n::L;

namespace {

constexpr float kSideW     = 264.f;
constexpr float kGridX     = kSideW + 28.f;
constexpr float kGridRight = 1240.f;
constexpr float kGridW     = kGridRight - kGridX;
constexpr float kGridY     = 148.f;
constexpr float kGap       = 16.f;
constexpr float kCellRadius = 11.f;
constexpr int   kGameRows  = 8;
constexpr float kGameRowH  = 58.f;

const Color kWhite(245, 250, 252, 255);
const Color kMuted(162, 178, 188, 255);

enum FooterAction {
    FaSelect = 1, FaBack, FaX, FaY, FaPrev, FaNext, FaApply, FaCancel,
};

SDL_FPoint cellSize(ArtKind kind) {
    if (kind == ArtKind::Cover) {
        const float s = std::floor((kGridW - 3.f * kGap) / 4.f);
        return {s, s};
    }
    const float w = std::floor((kGridW - kGap) / 2.f);
    return {w, std::floor(w * art::kHeroH / art::kHeroW)};
}

SDL_FRect previewArea(ArtKind kind) {
    if (kind == ArtKind::Cover) return {(Renderer::W - 440.f) * 0.5f, 80.f, 440.f, 440.f};
    const float w = 1100.f, h = std::floor(w * art::kHeroH / art::kHeroW);
    return {(Renderer::W - w) * 0.5f, 122.f, w, h};
}

SDL_Texture* upload(SDL_Renderer* ren, SDL_Surface* s) {
    SDL_Texture* t = SDL_CreateTextureFromSurface(ren, s);
    if (t) {
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    }
    return t;
}

const char* kindName(ArtKind k) {
    return k == ArtKind::Cover ? "Cover 1:1" : L("Hero Lebar", "Wide Hero");
}

const char* sourceName(bool steamGrid) {
    return steamGrid ? "SteamGridDB" : L("Kartu SD", "SD Card");
}

std::string errorText(ArtErr e, int httpCode) {
    char buf[96];
    switch (e) {
        case ArtErr::None:
        case ArtErr::Cancelled:   return L("Dibatalkan", "Cancelled");
        case ArtErr::NoKey:       return L("Kunci API SteamGridDB belum diatur", "No SteamGridDB API key set");
        case ArtErr::BadKey:      return L("Kunci API ditolak SteamGridDB", "SteamGridDB rejected the API key");
        case ArtErr::NotFound:    return L("Gambar tidak lagi tersedia", "The image is no longer available");
        case ArtErr::RateLimited: return L("Terlalu banyak permintaan ke SteamGridDB",
                                           "Too many requests to SteamGridDB");
        case ArtErr::Http:
            std::snprintf(buf, sizeof(buf), L("SteamGridDB sedang bermasalah (HTTP %d)",
                                              "SteamGridDB has a problem (HTTP %d)"), httpCode);
            return buf;
        case ArtErr::Offline:     return L("Tidak ada koneksi internet", "No internet connection");
        case ArtErr::Dns:         return L("Alamat SteamGridDB tidak ditemukan (DNS)",
                                           "Could not find SteamGridDB (DNS)");
        case ArtErr::Timeout:     return L("Koneksi terputus atau terlalu lama",
                                           "The connection dropped or timed out");
        case ArtErr::Tls:         return L("Koneksi aman ke SteamGridDB gagal",
                                           "Could not connect to SteamGridDB securely");
        case ArtErr::BadReply:    return L("Balasan SteamGridDB tidak dapat dibaca",
                                           "Could not read the reply from SteamGridDB");
        case ArtErr::TooLarge:    return L("Gambar terlalu besar (maksimal 4096 px per sisi)",
                                           "The image is too large (4096 px per side at most)");
        case ArtErr::BadImage:    return L("File gambar rusak atau tidak didukung",
                                           "The image is damaged or not supported");
        case ArtErr::NoMemory:    return L("Memori tidak cukup untuk memproses gambar",
                                           "Not enough memory to process the image");
        case ArtErr::EncodeFailed: return L("Gambar gagal diubah ke JPEG",
                                            "Could not convert the image to JPEG");
        case ArtErr::WriteFailed: return L("Gagal menulis ke kartu SD", "Could not write to the SD card");
    }
    return {};
}

} // namespace

// ---------------------------------------------------------------- Lifecycle

void ArtworkScreen::open(const GameRegistry& games, int slot) {
    if (games.count() == 0) return;
    slot_ = std::max(0, std::min(slot, (int)games.count() - 1));
    const GameDef& d = games.def((size_t)slot_);
    if (d.id != slotId_) {
        games_.clear();
        gameIdx_ = -1;
        query_ = d.artQuery.empty() ? d.title : d.artQuery;
    }
    slotId_ = d.id;
    slotTitle_ = d.title;
    inSidebar_ = false;
    sideFocus_ = SideCover;
    removeKeyTimer_ = 0.f;
    service_.loadKey();
    reload();
}

void ArtworkScreen::onClose() {
    service_.cancelAll();
    freeCells();
    closePreview();
    items_.clear();
    loading_ = loadingMore_ = applying_ = false;
}

void ArtworkScreen::shutdown() {
    onClose();
    service_.shutdown();
}

void ArtworkScreen::freeCells() {
    for (Cell& c : cells_) {
        if (c.tex) SDL_DestroyTexture(c.tex);
    }
    cells_.clear();
}

void ArtworkScreen::closePreview() {
    if (previewTex_) SDL_DestroyTexture(previewTex_);
    previewTex_ = nullptr;
    previewToken_ = 0;
    if (view_ == View::Preview) view_ = View::Grid;
}

ArtworkCmd ArtworkScreen::toast(const std::string& msg, ArtworkCmd kind) {
    toastMsg_ = msg;
    return kind;
}

// ---------------------------------------------------------------- Listing

void ArtworkScreen::reload() {
    service_.cancelAll();
    closePreview();
    freeCells();
    view_ = View::Grid;
    items_.clear();
    focus_ = page_ = apiPage_ = 0;
    more_ = loading_ = loadingMore_ = false;
    err_ = ArtErr::None;
    httpCode_ = 0;

    if (source_ == Source::SdCard) {
        items_ = ArtworkService::listLocal();
        requestCells();
        return;
    }
    if (!service_.hasKey()) {
        err_ = ArtErr::NoKey;
        return;
    }
    if (gameIdx_ >= 0) {
        loadImages();
        return;
    }
    loading_ = true;
    service_.search(query_);
}

void ArtworkScreen::loadImages() {
    freeCells();
    items_.clear();
    focus_ = page_ = apiPage_ = 0;
    more_ = loadingMore_ = false;
    err_ = ArtErr::None;
    loading_ = true;
    view_ = View::Grid;
    service_.setThumbs({});
    service_.listImages(games_[(size_t)gameIdx_].id, kind_, 0);
}

void ArtworkScreen::showGames() {
    if (games_.empty() || source_ != Source::SteamGrid) return;
    view_ = View::Games;
    inSidebar_ = false;
    gameFocus_ = std::max(0, gameIdx_);
    gameTop_ = std::max(0, gameFocus_ - kGameRows + 1);
}

void ArtworkScreen::requestCells() {
    freeCells();
    token_ = ++nextToken_;
    const SDL_FPoint size = cellSize(kind_);
    const int first = page_ * perPage();
    const int n = std::max(0, std::min(perPage(), (int)items_.size() - first));
    cells_.resize((size_t)n);
    std::vector<ArtThumbRequest> reqs;
    for (int i = 0; i < n; ++i) {
        ArtThumbRequest q;
        q.token = token_;
        q.index = i;
        q.kind = kind_;
        q.item = items_[(size_t)(first + i)];
        q.w = (int)size.x;
        q.h = (int)size.y;
        q.radius = kCellRadius;
        reqs.push_back(std::move(q));
    }
    service_.setThumbs(std::move(reqs));
}

void ArtworkScreen::setFocus(int index) {
    if (items_.empty()) return;
    focus_ = std::max(0, std::min(index, (int)items_.size() - 1));
    const int page = focus_ / perPage();
    if (page != page_) {
        page_ = page;
        requestCells();
    }
    // Fetch the next batch before the user reaches the end of the current one.
    if (more_ && !loadingMore_ && !loading_ && focus_ + 2 * perPage() >= (int)items_.size()) {
        loadingMore_ = true;
        service_.listImages(games_[(size_t)gameIdx_].id, kind_, apiPage_ + 1);
    }
}

void ArtworkScreen::turnPage(int delta) {
    const int target = page_ + delta;
    const int last = items_.empty() ? 0 : ((int)items_.size() - 1) / perPage();
    if (target < 0 || target > last) return;
    setFocus(target * perPage() + focus_ % perPage());
}

// ---------------------------------------------------------------- Worker results

ArtworkCmd ArtworkScreen::update(float dt, SDL_Renderer* ren) {
    if (removeKeyTimer_ > 0.f) removeKeyTimer_ = std::max(0.f, removeKeyTimer_ - dt);

    ArtThumb t;
    for (int i = 0; i < 2 && service_.takeThumb(t); ++i) { // at most two uploads per frame
        SDL_Texture* tex = t.surface ? upload(ren, t.surface) : nullptr;
        SDL_FreeSurface(t.surface);
        if (previewToken_ != 0 && t.token == previewToken_) {
            if (previewTex_) SDL_DestroyTexture(previewTex_);
            previewTex_ = tex;
        } else if (t.token == token_ && t.index >= 0 && (size_t)t.index < cells_.size()) {
            Cell& c = cells_[(size_t)t.index];
            if (c.tex) SDL_DestroyTexture(c.tex);
            c.tex = tex;
            c.state = tex ? Cell::Ready : Cell::Failed;
        } else if (tex) {
            SDL_DestroyTexture(tex);
        }
    }

    ArtEvent ev;
    if (!service_.poll(ev)) return ArtworkCmd::None;

    switch (ev.type) {
        case ArtEvent::Type::Games:
            loading_ = false;
            err_ = ev.err;
            httpCode_ = ev.httpCode;
            if (ev.err != ArtErr::None) break;
            games_ = std::move(ev.games);
            gameIdx_ = games_.empty() ? -1 : 0;
            if (gameIdx_ >= 0) loadImages();
            break;

        case ArtEvent::Type::Images: {
            const bool append = loadingMore_;
            loading_ = loadingMore_ = false;
            if (ev.err != ArtErr::None) {
                if (append) {
                    more_ = false; // keep what is already listed
                    return toast(errorText(ev.err, ev.httpCode), ArtworkCmd::ToastWarning);
                }
                err_ = ev.err;
                httpCode_ = ev.httpCode;
                break;
            }
            const size_t before = items_.size();
            for (ArtItem& it : ev.items) items_.push_back(std::move(it));
            more_ = ev.more;
            if (append) ++apiPage_;
            // Refill only when the visible page gained pictures.
            if (before < (size_t)(page_ + 1) * perPage() && items_.size() > before) requestCells();
            break;
        }

        case ArtEvent::Type::Applied:
            applying_ = false;
            applog::line("apply 8: result %d reached the screen", (int)ev.err);
            if (ev.err == ArtErr::None) {
                closePreview();
                return toast((kind_ == ArtKind::Cover ? L("Cover baru dipasang untuk ", "New cover applied to ")
                                                      : L("Hero baru dipasang untuk ", "New hero applied to ")) +
                                 slotTitle_, ArtworkCmd::ArtChanged);
            }
            if (ev.err == ArtErr::Cancelled) return toast(errorText(ev.err, 0), ArtworkCmd::ToastInfo);
            return toast(errorText(ev.err, ev.httpCode), ArtworkCmd::ToastError);
    }
    return ArtworkCmd::None;
}

// ---------------------------------------------------------------- Actions

ArtworkCmd ArtworkScreen::enterKey() {
    std::string text;
    const sys::KeyboardResult res = sys::keyboard(
        L("Kunci API SteamGridDB", "SteamGridDB API Key"),
        L("Buat gratis di steamgriddb.com/profile/preferences",
          "Create one for free at steamgriddb.com/profile/preferences"),
        "", 128, text);
    if (res == sys::KeyboardResult::Unavailable) {
        return toast(std::string(L("Keyboard tidak tersedia. Simpan kunci di ",
                                   "Keyboard unavailable. Save the key in ")) + ArtworkService::kKeyPath,
                     ArtworkCmd::ToastWarning);
    }
    if (res != sys::KeyboardResult::Ok || text.empty()) return ArtworkCmd::None;
    if (!service_.saveKey(text)) {
        return toast(L("Kunci tidak valid atau gagal disimpan", "The key is invalid or could not be saved"),
                     ArtworkCmd::ToastError);
    }
    source_ = Source::SteamGrid;
    inSidebar_ = false;
    reload();
    return toast(L("Kunci API disimpan di kartu SD", "API key saved on the SD card"), ArtworkCmd::ToastSuccess);
}

ArtworkCmd ArtworkScreen::enterSearch() {
    if (!service_.hasKey()) return enterKey();
    std::string text;
    const sys::KeyboardResult res = sys::keyboard(
        L("Cari Game di SteamGridDB", "Search Games on SteamGridDB"),
        L("Nama game", "Game name"), query_, 80, text);
    if (res == sys::KeyboardResult::Unavailable) {
        return toast(L("Keyboard tidak tersedia", "Keyboard unavailable"), ArtworkCmd::ToastWarning);
    }
    if (res != sys::KeyboardResult::Ok || text.find_first_not_of(' ') == std::string::npos) {
        return ArtworkCmd::None;
    }
    query_ = text;
    games_.clear();
    gameIdx_ = -1;
    inSidebar_ = false;
    reload();
    return ArtworkCmd::None;
}

ArtworkCmd ArtworkScreen::restoreDefault() {
    const std::string path = ArtworkService::pickedPath(kind_, slotId_);
    if (!fsx::isFile(path)) {
        return toast(kind_ == ArtKind::Cover ? L("Cover sudah memakai gambar bawaan", "The cover is already the default")
                                             : L("Hero sudah memakai gambar bawaan", "The hero is already the default"),
                     ArtworkCmd::ToastInfo);
    }
    if (remove(path.c_str()) != 0) {
        return toast(errorText(ArtErr::WriteFailed, 0), ArtworkCmd::ToastError);
    }
    return toast((kind_ == ArtKind::Cover ? L("Cover bawaan dipulihkan untuk ", "Default cover restored for ")
                                          : L("Hero bawaan dipulihkan untuk ", "Default hero restored for ")) +
                     slotTitle_, ArtworkCmd::ArtChanged);
}

ArtworkCmd ArtworkScreen::activateSide(int item) {
    sideFocus_ = item;
    switch (item) {
        case SideCover:
        case SideHero:
            kind_ = item == SideCover ? ArtKind::Cover : ArtKind::Hero;
            break;
        case SideSteamGrid:
        case SideSdCard:
            source_ = item == SideSteamGrid ? Source::SteamGrid : Source::SdCard;
            break;
        case SideKey:     return enterKey();
        case SideRestore: return restoreDefault();
        default:          return ArtworkCmd::None;
    }
    inSidebar_ = false;
    reload();
    return ArtworkCmd::None;
}

ArtworkScreen::EmptyAction ArtworkScreen::emptyAction() const {
    if (loading_ || !items_.empty()) return EmptyAction::None;
    if (source_ == Source::SdCard) return EmptyAction::Rescan;
    if (err_ == ArtErr::NoKey || err_ == ArtErr::BadKey) return EmptyAction::EnterKey;
    if (err_ != ArtErr::None) return EmptyAction::Retry;
    return EmptyAction::Search;
}

ArtworkCmd ArtworkScreen::activateEmpty() {
    switch (emptyAction()) {
        case EmptyAction::EnterKey: return enterKey();
        case EmptyAction::Search:   return enterSearch();
        case EmptyAction::Retry:
        case EmptyAction::Rescan:   reload(); break;
        case EmptyAction::None:     break;
    }
    return ArtworkCmd::None;
}

void ArtworkScreen::openPreview() {
    if (items_.empty()) return;
    if (previewTex_) SDL_DestroyTexture(previewTex_);
    previewTex_ = nullptr;
    view_ = View::Preview;
    const SDL_FRect area = previewArea(kind_);
    ArtThumbRequest q;
    q.token = previewToken_ = ++nextToken_;
    q.kind = kind_;
    q.item = items_[(size_t)focus_];
    q.w = (int)area.w;
    q.h = (int)area.h;
    q.radius = 14.f;
    service_.addThumbFirst(std::move(q));
}

ArtworkCmd ArtworkScreen::applyFocused() {
    if (applying_ || items_.empty()) return ArtworkCmd::None;
    applying_ = true;
    loadingMore_ = false; // the new job replaces a running listing
    applog::line("apply 1: %s for %s requested", kind_ == ArtKind::Cover ? "cover" : "hero", slotId_.c_str());
    service_.apply(items_[(size_t)focus_], kind_, slotId_);
    return ArtworkCmd::None;
}

// ---------------------------------------------------------------- Input

ArtworkCmd ArtworkScreen::handleButtons(uint64_t down, uint64_t nav) {
    if (applying_) {
        if (down & HidNpadButton_B) service_.abortJob();
        return ArtworkCmd::None;
    }

    if (view_ == View::Preview) {
        if (down & HidNpadButton_B) {
            closePreview();
        } else if (down & HidNpadButton_A) {
            return applyFocused();
        } else if ((nav & HidNpadButton_AnyLeft) || (down & HidNpadButton_L)) {
            if (focus_ > 0) { setFocus(focus_ - 1); openPreview(); }
        } else if ((nav & HidNpadButton_AnyRight) || (down & HidNpadButton_R)) {
            if (focus_ + 1 < (int)items_.size()) { setFocus(focus_ + 1); openPreview(); }
        }
        return ArtworkCmd::None;
    }

    if (view_ == View::Games) {
        const int n = (int)games_.size();
        if (down & (HidNpadButton_B | HidNpadButton_Y)) {
            view_ = View::Grid;
        } else if (down & HidNpadButton_X) {
            return enterSearch();
        } else if (down & HidNpadButton_A) {
            gameIdx_ = gameFocus_;
            loadImages();
        } else if (nav & HidNpadButton_AnyUp) {
            gameFocus_ = std::max(0, gameFocus_ - 1);
        } else if (nav & HidNpadButton_AnyDown) {
            gameFocus_ = std::min(n - 1, gameFocus_ + 1);
        }
        gameTop_ = std::max(gameFocus_ - kGameRows + 1, std::min(gameTop_, gameFocus_));
        return ArtworkCmd::None;
    }

    if (down & HidNpadButton_B) return ArtworkCmd::Back;

    if (inSidebar_ && sideFocus_ == SideKey && (down & HidNpadButton_X) && service_.hasKey()) {
        if (removeKeyTimer_ <= 0.f) {
            removeKeyTimer_ = 4.f;
            return toast(L("Tekan X sekali lagi untuk menghapus kunci API", "Press X again to remove the API key"),
                         ArtworkCmd::ToastWarning);
        }
        removeKeyTimer_ = 0.f;
        const bool ok = service_.removeKey();
        if (source_ == Source::SteamGrid) reload();
        return ok ? toast(L("Kunci API dihapus dari kartu SD", "API key removed from the SD card"),
                          ArtworkCmd::ToastSuccess)
                  : toast(errorText(ArtErr::WriteFailed, 0), ArtworkCmd::ToastError);
    }
    if (down & HidNpadButton_X) {
        if (source_ == Source::SteamGrid) return enterSearch();
        reload();
        return toast(L("Folder artwork dipindai ulang", "Artwork folder rescanned"), ArtworkCmd::ToastSuccess);
    }
    if (down & HidNpadButton_Y) {
        showGames();
        return ArtworkCmd::None;
    }

    if (down & (HidNpadButton_L | HidNpadButton_R)) {
        inSidebar_ = inSidebar_ && items_.empty();
        turnPage((down & HidNpadButton_L) ? -1 : 1);
        return ArtworkCmd::None;
    }

    if (inSidebar_) {
        if (nav & HidNpadButton_AnyUp) sideFocus_ = std::max(0, sideFocus_ - 1);
        else if (nav & HidNpadButton_AnyDown) sideFocus_ = std::min(SideCount - 1, sideFocus_ + 1);
        else if (nav & HidNpadButton_AnyRight) inSidebar_ = false;
        else if (down & HidNpadButton_A) return activateSide(sideFocus_);
        return ArtworkCmd::None;
    }

    const int col = (focus_ % perPage()) % cols();
    if (nav & HidNpadButton_AnyLeft) {
        if (items_.empty() || col == 0) {
            inSidebar_ = true;
        } else {
            setFocus(focus_ - 1);
        }
    } else if (items_.empty()) {
        if (down & HidNpadButton_A) return activateEmpty();
    } else if (nav & HidNpadButton_AnyRight) {
        if (col + 1 < cols()) {
            if (focus_ + 1 < (int)items_.size()) setFocus(focus_ + 1);
        } else if ((page_ + 1) * perPage() < (int)items_.size()) {
            setFocus((page_ + 1) * perPage() + focus_ % perPage() - col); // same row, first column
        }
    } else if (nav & HidNpadButton_AnyUp) {
        if (focus_ >= cols()) setFocus(focus_ - cols());
    } else if (nav & HidNpadButton_AnyDown) {
        const int lastRow = ((int)items_.size() - 1) / cols();
        if (focus_ / cols() < lastRow) setFocus(focus_ + cols());
    } else if (down & HidNpadButton_A) {
        openPreview();
    }
    return ArtworkCmd::None;
}

ArtworkCmd ArtworkScreen::handleTap(float x, float y) {
    switch (ui::hitFooterBar(footerItems_, x, y)) {
        case FaSelect: return handleButtons(HidNpadButton_A, 0);
        case FaApply:  return handleButtons(HidNpadButton_A, 0);
        case FaBack:
        case FaCancel: return handleButtons(HidNpadButton_B, 0);
        case FaX:      return handleButtons(HidNpadButton_X, 0);
        case FaY:      return handleButtons(HidNpadButton_Y, 0);
        case FaPrev:   return handleButtons(HidNpadButton_L, 0);
        case FaNext:   return handleButtons(HidNpadButton_R, 0);
        default: break;
    }
    if (applying_) return ArtworkCmd::None;

    if (view_ == View::Preview) {
        if (ui::rectContains(applyBtnRect_, x, y)) return applyFocused();
        if (!ui::rectContains(previewRect_, x, y)) closePreview();
        return ArtworkCmd::None;
    }

    if (ui::rectContains(topBar_.breadcrumbBackRect, x, y)) return ArtworkCmd::Back;
    if (ui::rectContains(topBar_.hwPillRect, x, y)) return ArtworkCmd::OpenDeviceCheck;

    for (int i = 0; i < SideCount; ++i) {
        if (ui::rectContains(sideRects_[i], x, y)) {
            if (i == SideKey) inSidebar_ = true; // reveals the "remove key" hint
            return activateSide(i);
        }
    }
    if (ui::rectContains(searchBtnRect_, x, y)) return handleButtons(HidNpadButton_X, 0);
    if (ui::rectContains(gamesBtnRect_, x, y)) return handleButtons(HidNpadButton_Y, 0);
    if (ui::rectContains(emptyBtnRect_, x, y)) return activateEmpty();

    if (view_ == View::Games) {
        for (size_t i = 0; i < gameRects_.size(); ++i) {
            if (ui::rectContains(gameRects_[i], x, y)) {
                gameIdx_ = gameTop_ + (int)i;
                loadImages();
                break;
            }
        }
        return ArtworkCmd::None;
    }
    for (size_t i = 0; i < cells_.size(); ++i) {
        if (ui::rectContains(cells_[i].rect, x, y)) {
            inSidebar_ = false;
            setFocus(page_ * perPage() + (int)i);
            openPreview();
            break;
        }
    }
    return ArtworkCmd::None;
}

void ArtworkScreen::handleTouchUp(float totalDx, float totalDy) {
    if (applying_ || std::fabs(totalDx) < 60.f || std::fabs(totalDx) < std::fabs(totalDy) * 1.2f) return;
    if (view_ == View::Grid) {
        inSidebar_ = false;
        turnPage(totalDx < 0.f ? 1 : -1);
    } else if (view_ == View::Preview) {
        handleButtons(totalDx < 0.f ? HidNpadButton_R : HidNpadButton_L, 0);
    }
}

// ---------------------------------------------------------------- Drawing

void ArtworkScreen::drawSidebar(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    r.fillRect({0.f, ui::kTopBarH, kSideW, ui::kFooterY - ui::kTopBarH}, Color(10, 16, 20, 148));
    r.fillRect({kSideW, ui::kTopBarH, 1.f, ui::kFooterY - ui::kTopBarH}, Color(255, 255, 255, 20));

    auto item = [&](int idx, float y, Icon icon, const char* label, bool active) {
        const SDL_FRect rc{16.f, y, kSideW - 32.f, 40.f};
        sideRects_[idx] = rc;
        const bool focused = inSidebar_ && sideFocus_ == idx;
        const bool pressed = ctx.touch.active && ui::rectContains(rc, ctx.touch.x, ctx.touch.y);
        if (active) r.fillRoundRect(rc, 10.f, Color(pal.accent.r, pal.accent.g, pal.accent.b, 38));
        else if (pressed || focused) r.fillRoundRect(rc, 10.f, Color(255, 255, 255, 16));
        if (focused) r.strokeRoundRect(rc, 10.f, 1.8f, pal.accent.withAlpha(0.95f));
        else if (active) r.strokeRoundRect(rc, 10.f, 1.2f, pal.accent.withAlpha(0.50f));
        const float cy = rc.y + 20.f;
        r.texture(ctx.icons.get(icon), {rc.x + 12.f, cy - 9.f, 18.f, 18.f}, active ? pal.accentSoft : kMuted);
        r.textFit(label, rc.x + 40.f, cy, 14, active ? pal.accentSoft : kWhite.withAlpha(0.86f), rc.w - 50.f,
                  active);
    };

    r.text(L("JENIS ARTWORK", "ARTWORK TYPE"), 24.f, 84.f, 12, kMuted, true);
    item(SideCover, 98.f, Icon::Gamepad, kindName(ArtKind::Cover), kind_ == ArtKind::Cover);
    item(SideHero, 142.f, Icon::Camera, kindName(ArtKind::Hero), kind_ == ArtKind::Hero);
    r.text(L("SUMBER", "SOURCE"), 24.f, 204.f, 12, kMuted, true);
    item(SideSteamGrid, 218.f, Icon::Download, sourceName(true), source_ == Source::SteamGrid);
    item(SideSdCard, 262.f, Icon::SdCard, sourceName(false), source_ == Source::SdCard);
    r.text(L("LAINNYA", "MORE"), 24.f, 324.f, 12, kMuted, true);
    item(SideKey, 338.f, Icon::Lock,
         service_.hasKey() ? L("Ganti Kunci API", "Change API Key") : L("Masukkan Kunci API", "Enter API Key"), false);
    item(SideRestore, 382.f, Icon::Trash,
         kind_ == ArtKind::Cover ? L("Pulihkan Cover", "Restore Cover") : L("Pulihkan Hero", "Restore Hero"), false);

    r.fillRect({22.f, 438.f, kSideW - 44.f, 1.f}, Color(255, 255, 255, 18));
    r.text(L("SAAT INI", "CURRENT"), 24.f, 460.f, 12, kMuted, true);
    if (kind_ == ArtKind::Cover) {
        const SDL_FRect rc{24.f, 476.f, 172.f, 172.f};
        r.texture(ctx.covers[slot_], rc);
        r.strokeRoundRect(rc, rc.w * art::kCoverRadius, 1.f, Color(255, 255, 255, 30));
    } else {
        const SDL_FRect rc{24.f, 476.f, 216.f, 70.f};
        r.textureCover(ctx.hero, rc);
        r.strokeRoundRect(rc, 4.f, 1.f, Color(255, 255, 255, 30));
    }
}

std::string ArtworkScreen::statusHeadline() const {
    if (source_ == Source::SdCard) return L("Belum Ada Gambar di Kartu SD", "No Pictures on the SD Card Yet");
    if (err_ == ArtErr::NoKey) return L("SteamGridDB Memerlukan Kunci API Anda", "SteamGridDB Needs Your API Key");
    if (err_ != ArtErr::None) return errorText(err_, httpCode_);
    if (games_.empty()) return L("Game Tidak Ditemukan di SteamGridDB", "Game Not Found on SteamGridDB");
    return kind_ == ArtKind::Cover ? L("Belum Ada Cover 1:1 untuk Game Ini", "No 1:1 Covers for This Game")
                                   : L("Belum Ada Hero untuk Game Ini", "No Heroes for This Game");
}

std::string ArtworkScreen::statusTip() const {
    if (source_ == Source::SdCard) {
        return L("Salin file .png, .jpg atau .webp ke folder di atas, lalu pindai ulang.",
                 "Copy .png, .jpg or .webp files to the folder above, then rescan.");
    }
    switch (err_) {
        case ArtErr::NoKey:
        case ArtErr::BadKey:
            return L("Buat gratis di steamgriddb.com/profile/preferences. Opsional: Kartu SD tetap bisa dipakai.",
                     "Free at steamgriddb.com/profile/preferences. Optional: SD Card works without it.");
        case ArtErr::RateLimited: return L("Tunggu sebentar, lalu coba lagi.", "Wait a moment, then try again.");
        case ArtErr::Tls:
            return L("Periksa tanggal & jam konsol, atau halaman login Wi-Fi.",
                     "Check the console's date & time, or a Wi-Fi login page.");
        case ArtErr::None:
            return L("Coba nama lain, misalnya judul resmi dalam bahasa Inggris.",
                     "Try another name, such as the official English title.");
        default: return L("Periksa Wi-Fi, lalu coba lagi.", "Check Wi-Fi, then try again.");
    }
}

void ArtworkScreen::drawStatusCard(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const float cardW = 660.f;
    const SDL_FRect card{kGridX + (kGridW - cardW) * 0.5f, 250.f, cardW, 226.f};
    const float cx = card.x + cardW * 0.5f;
    ui::drawGlassCard(r, ctx, card, 16.f);

    if (loading_) {
        r.texture(ctx.icons.get(Icon::Download), {cx - 20.f, card.y + 44.f, 40.f, 40.f}, pal.accentSoft);
        r.textFit(gameIdx_ < 0 ? L("Mencari game...", "Searching for the game...")
                               : L("Memuat daftar gambar...", "Loading pictures..."),
                  cx, card.y + 118.f, 18, kWhite, cardW - 48.f, true, HAlign::Center);
        for (int i = 0; i < 3; ++i) {
            const float a = 0.25f + 0.75f * std::max(0.f, std::sin(ctx.time * 4.5f - i * 0.8f));
            r.fillCircle(cx + (i - 1) * 18.f, card.y + 160.f, 4.f, pal.accent.withAlpha(a));
        }
        return;
    }

    const EmptyAction act = emptyAction();
    r.texture(ctx.icons.get(act == EmptyAction::EnterKey ? Icon::Lock
                            : act == EmptyAction::Retry  ? Icon::Warn
                            : act == EmptyAction::Rescan ? Icon::Folder : Icon::Info),
              {cx - 20.f, card.y + 24.f, 40.f, 40.f}, pal.accentSoft);
    r.textFit(statusHeadline(), cx, card.y + 90.f, 18, kWhite, cardW - 48.f, true, HAlign::Center);
    std::string where;
    if (act == EmptyAction::Rescan) where = ArtworkService::kLocalDir;
    else if (act == EmptyAction::EnterKey) where = ArtworkService::kKeyPath;
    else where = "\"" + query_ + "\"";
    r.textFit(where, cx, card.y + 116.f, 13, pal.accentSoft, cardW - 48.f, false, HAlign::Center);
    r.textFit(statusTip(), cx, card.y + 140.f, 13, kMuted, cardW - 40.f, false, HAlign::Center);

    emptyBtnRect_ = {cx - 120.f, card.y + 166.f, 240.f, 42.f};
    const char* label = act == EmptyAction::EnterKey ? L("Masukkan Kunci API", "Enter API Key")
                        : act == EmptyAction::Retry  ? L("Coba Lagi", "Try Again")
                        : act == EmptyAction::Rescan ? L("Pindai Ulang", "Rescan")
                                                     : L("Cari Nama Lain", "Search Another Name");
    const Icon icon = act == EmptyAction::EnterKey ? Icon::Lock
                      : act == EmptyAction::Search ? Icon::Search : Icon::Update;
    ui::drawPrimaryButton(r, ctx, emptyBtnRect_, label, !inSidebar_,
                          icon, Btn::None, 10.f);
}

void ArtworkScreen::drawGrid(Renderer& r, const DashCtx& ctx) {
    if (items_.empty()) {
        drawStatusCard(r, ctx);
        return;
    }
    const SDL_FPoint size = cellSize(kind_);
    for (size_t i = 0; i < cells_.size(); ++i) {
        Cell& c = cells_[i];
        c.rect = {kGridX + ((int)i % cols()) * (size.x + kGap), kGridY + ((int)i / cols()) * (size.y + kGap),
                  size.x, size.y};
        const bool focused = !inSidebar_ && page_ * perPage() + (int)i == focus_;
        if (focused) ui::drawFocusRing(r, c.rect, kCellRadius, 1.f, ctx.settings.theme);
        r.fillRoundRect(c.rect, kCellRadius, Color(16, 24, 28, 220));
        if (c.tex) {
            r.texture(c.tex, c.rect);
        } else {
            const float a = c.state == Cell::Failed ? 0.35f : 0.14f + 0.10f * std::sin(ctx.time * 4.f + i * 0.5f);
            r.texture(ctx.icons.get(c.state == Cell::Failed ? Icon::Cross : Icon::Camera),
                      {c.rect.x + size.x * 0.5f - 16.f, c.rect.y + size.y * 0.5f - 16.f, 32.f, 32.f},
                      kWhite.withAlpha(a));
        }
        if (!focused) r.strokeRoundRect(c.rect, kCellRadius, 1.f, Color(255, 255, 255, 28));
    }

    const ArtItem& it = items_[(size_t)focus_];
    std::string info = it.label;
    if (it.w > 0 && it.h > 0) {
        char dim[48];
        std::snprintf(dim, sizeof(dim), "%s%d x %d", info.empty() ? "" : "  \xE2\x80\xA2  ", it.w, it.h);
        info += dim;
    }
    r.textFit(info, kGridX, 648.f, 13, kMuted, 640.f);
    char pg[64];
    std::snprintf(pg, sizeof(pg), L("Halaman %d / %d%s", "Page %d / %d%s"), page_ + 1,
                  ((int)items_.size() - 1) / perPage() + 1, more_ ? "+" : "");
    r.text(pg, kGridRight, 648.f, 13, kMuted, false, HAlign::Right);
}

void ArtworkScreen::drawGames(Renderer& r, const DashCtx& ctx) {
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    gameRects_.clear();
    for (int i = 0; i < kGameRows && gameTop_ + i < (int)games_.size(); ++i) {
        const int idx = gameTop_ + i;
        const ArtGame& g = games_[(size_t)idx];
        const SDL_FRect rc{kGridX, kGridY + i * kGameRowH, kGridW, kGameRowH - 8.f};
        gameRects_.push_back(rc);
        const float cy = rc.y + rc.h * 0.5f;
        r.fillRoundRect(rc, 11.f, Color(20, 29, 34, 214));
        if (idx == gameFocus_) ui::drawFocusRing(r, rc, 11.f, 1.f, ctx.settings.theme);
        else r.strokeRoundRect(rc, 11.f, 1.f, Color(255, 255, 255, 22));
        const bool chosen = idx == gameIdx_;
        r.textFit(g.name, rc.x + 20.f, cy, 16, chosen ? pal.accentSoft : kWhite, rc.w - 180.f, chosen);
        if (g.year > 0) r.text(std::to_string(g.year), rc.x + rc.w - 56.f, cy, 14, kMuted, false, HAlign::Right);
        if (chosen) r.texture(ctx.icons.get(Icon::Check), {rc.x + rc.w - 38.f, cy - 9.f, 18.f, 18.f}, pal.accentSoft);
    }
    char pg[64];
    std::snprintf(pg, sizeof(pg), "%d / %zu", gameFocus_ + 1, games_.size());
    r.text(pg, kGridRight, 648.f, 13, kMuted, false, HAlign::Right);
}

void ArtworkScreen::drawPreview(Renderer& r, const DashCtx& ctx) {
    r.fillRect({0.f, ui::kTopBarH, (float)Renderer::W, ui::kFooterY - ui::kTopBarH}, Color(5, 9, 12, 238));
    const ThemePalette& pal = themePalette(ctx.settings.theme);
    const ArtItem& it = items_[(size_t)focus_];
    previewRect_ = previewArea(kind_);

    // The small grid picture stands in until the larger preview is ready.
    const size_t cell = (size_t)(focus_ - page_ * perPage());
    SDL_Texture* tex = previewTex_ ? previewTex_ : (cell < cells_.size() ? cells_[cell].tex : nullptr);
    r.fillRoundRect(previewRect_, 14.f, Color(16, 24, 28, 255));
    if (tex) {
        r.texture(tex, previewRect_);
    } else {
        r.texture(ctx.icons.get(Icon::Camera), {previewRect_.x + previewRect_.w * 0.5f - 22.f,
                  previewRect_.y + previewRect_.h * 0.5f - 22.f, 44.f, 44.f}, kWhite.withAlpha(0.2f));
    }
    r.strokeRoundRect(previewRect_, 14.f, 1.4f, pal.accent.withAlpha(0.60f));

    std::string info = it.label;
    if (it.w > 0 && it.h > 0) info += "  \xE2\x80\xA2  " + std::to_string(it.w) + " x " + std::to_string(it.h);
    r.textFit(info, Renderer::W * 0.5f, 546.f, 15, kWhite, 980.f, true, HAlign::Center);
    r.textFit(it.path.empty() ? L("Pratinjau kecil. Kualitas penuh diunduh saat dipasang.",
                                  "Small preview. Full quality is downloaded when you apply it.")
                              : L("Gambar dipotong di tengah agar pas. File asli tidak diubah.",
                                  "The picture is centre-cropped to fit. The original file is not changed."),
              Renderer::W * 0.5f, 570.f, 13, kMuted, 980.f, false, HAlign::Center);

    applyBtnRect_ = {Renderer::W * 0.5f - 170.f, 594.f, 340.f, 48.f};
    if (!applying_) {
        ui::drawPrimaryButton(r, ctx, applyBtnRect_,
                              kind_ == ArtKind::Cover ? L("Pasang sebagai Cover", "Use as Cover")
                                                      : L("Pasang sebagai Hero", "Use as Hero"),
                              true, Icon::Check, Btn::None, 12.f);
        return;
    }
    int64_t now = 0, total = 0;
    service_.applyProgress(now, total);
    std::string label = L("Memasang...", "Applying...");
    if (it.path.empty() && now > 0 && (total <= 0 || now < total)) {
        char buf[64];
        if (total > 0) std::snprintf(buf, sizeof(buf), L("Mengunduh... %d%%", "Downloading... %d%%"),
                                     (int)(now * 100 / total));
        else std::snprintf(buf, sizeof(buf), L("Mengunduh... %.1f MB", "Downloading... %.1f MB"), now / 1048576.0);
        label = buf;
    }
    r.fillRoundRect(applyBtnRect_, 12.f, Color(24, 34, 40, 240));
    if (it.path.empty() && total > 0) {
        const float f = std::max(0.f, std::min(1.f, (float)((double)now / (double)total)));
        if (f > 0.07f) {
            r.fillRoundRect({applyBtnRect_.x, applyBtnRect_.y, applyBtnRect_.w * f, applyBtnRect_.h}, 12.f,
                            pal.accent.withAlpha(0.30f));
        }
    }
    r.strokeRoundRect(applyBtnRect_, 12.f, 1.2f, pal.accent.withAlpha(0.60f));
    r.text(label, Renderer::W * 0.5f, applyBtnRect_.y + 24.f, 15, kWhite, true, HAlign::Center);
}

void ArtworkScreen::draw(Renderer& r, const DashCtx& ctx) {
    r.background(ctx.time, ctx.settings.theme, ctx.settings.ambientGlowPct);
    emptyBtnRect_ = searchBtnRect_ = gamesBtnRect_ = applyBtnRect_ = {0, 0, 0, 0};
    for (Cell& c : cells_) c.rect = {0, 0, 0, 0};
    const bool steam = source_ == Source::SteamGrid;

    drawSidebar(r, ctx);

    // Header row: what is listed on the left, actions on the right.
    float right = kGridRight;
    if (!steam || service_.hasKey()) {
        searchBtnRect_ = {right - 130.f, 82.f, 130.f, 36.f};
        ui::drawSecondaryButton(r, ctx, searchBtnRect_, steam ? L("Cari", "Search") : L("Pindai", "Rescan"), false,
                                steam ? Icon::Search : Icon::Update, Btn::X, 9.f);
        right = searchBtnRect_.x - 10.f;
    }
    if (steam && games_.size() > 1 && view_ != View::Games) {
        gamesBtnRect_ = {right - 170.f, 82.f, 170.f, 36.f};
        ui::drawSecondaryButton(r, ctx, gamesBtnRect_, L("Ganti Game", "Change Game"), false, Icon::Gamepad,
                                Btn::Y, 9.f);
        right = gamesBtnRect_.x - 10.f;
    }
    const float headW = right - kGridX - 10.f;
    r.textFit(view_ == View::Games ? std::string(L("Pilih Game yang Cocok", "Choose the Matching Game"))
                                   : std::string(kindName(kind_)) + "  \xE2\x80\xA2  " + slotTitle_,
              kGridX, 92.f, 22, kWhite, headW, true);
    std::string sub = sourceName(steam);
    if (steam && view_ == View::Games) sub += ": \"" + query_ + "\"";
    else if (steam && gameIdx_ >= 0) sub += ": " + games_[(size_t)gameIdx_].name;
    r.textFit(sub, kGridX, 120.f, 13, kMuted, headW);

    if (view_ == View::Games) drawGames(r, ctx);
    else drawGrid(r, ctx);
    if (view_ == View::Preview && !items_.empty()) drawPreview(r, ctx);

    topBar_.isHomeTabs = false;
    topBar_.breadcrumbs = {L("Beranda", "Home"), slotTitle_, "Artwork"};
    ui::drawTopBar(r, ctx, topBar_);

    footerItems_.clear();
    if (applying_) {
        footerItems_.push_back({Btn::B, L("Batalkan", "Cancel"), FaCancel});
    } else if (view_ == View::Preview) {
        footerItems_.push_back({Btn::A, L("Pasang", "Apply"), FaApply});
        footerItems_.push_back({Btn::B, L("Kembali", "Back"), FaBack});
        footerItems_.push_back({Btn::L, L("Sebelumnya", "Previous"), FaPrev});
        footerItems_.push_back({Btn::R, L("Berikutnya", "Next"), FaNext});
    } else if (view_ == View::Games) {
        footerItems_.push_back({Btn::A, L("Pilih", "Select"), FaSelect});
        footerItems_.push_back({Btn::B, L("Kembali", "Back"), FaBack});
        footerItems_.push_back({Btn::X, L("Cari", "Search"), FaX});
    } else {
        footerItems_.push_back({Btn::A, L("Pilih", "Select"), FaSelect});
        footerItems_.push_back({Btn::B, L("Kembali", "Back"), FaBack});
        if (inSidebar_ && sideFocus_ == SideKey && service_.hasKey()) {
            footerItems_.push_back({Btn::X, L("Hapus Kunci", "Remove Key"), FaX});
        } else if (!steam || service_.hasKey()) {
            footerItems_.push_back({Btn::X, steam ? L("Cari", "Search") : L("Pindai Ulang", "Rescan"), FaX});
        }
        if (steam && games_.size() > 1) footerItems_.push_back({Btn::Y, L("Ganti Game", "Change Game"), FaY});
        if ((int)items_.size() > perPage()) {
            footerItems_.push_back({Btn::L, L("Hal. Sebelumnya", "Prev Page"), FaPrev});
            footerItems_.push_back({Btn::R, L("Hal. Berikutnya", "Next Page"), FaNext});
        }
    }
    ui::drawFooterBar(r, ctx, footerItems_, ui::FooterVariant::Default);
}

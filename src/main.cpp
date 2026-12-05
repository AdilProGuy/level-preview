#include <Geode/Geode.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <Geode/modify/LevelInfoLayer.hpp>
#include <Geode/modify/EditorUI.hpp>
#include <Geode/modify/CCKeyboardDispatcher.hpp>
#include <algorithm>
#include <vector>

using namespace geode::prelude;

static bool g_previewMode = false;
static bool g_pickingStart = false;
static bool g_practicing = false;
static GameObject* g_startPos = nullptr;
static Ref<LevelInfoLayer> g_infoLayer = nullptr;
static CCPoint g_touchStart = {0.f, 0.f};

// makes a sprite from an icon name, or nothing if the game doesn't have it
static CCSprite* safeFrameSprite(const char* name) {
    if (!CCSpriteFrameCache::sharedSpriteFrameCache()->spriteFrameByName(name)) {
        return nullptr;
    }
    return CCSprite::createWithSpriteFrameName(name);
}

// true while you are looking around (not practicing)
static bool previewViewActive() {
    auto lel = LevelEditorLayer::get();
    return g_previewMode && !g_practicing && lel &&
           lel->m_playbackMode != PlaybackMode::Playing;
}

// true during the short pause between dying and respawning
static bool previewLocked() {
    auto lel = LevelEditorLayer::get();
    return g_previewMode && g_practicing && lel &&
           lel->m_playbackMode != PlaybackMode::Playing;
}

// ---- portal info ----
struct PortalInfo {
    float x;
    int id;
};

struct HudStyle {
    const char* text;
    ccColor3B color;
};

// what the level looks like at one spot
struct LevelState {
    int mode = 12;    // portal id of the gamemode
    int speed = 201;  // portal id of the speed
    int size = 99;    // 99 normal, 101 mini
    bool dual = false;
    bool flip = false;
};

static bool isModePortal(int id) {
    return id == 12 || id == 13 || id == 47 || id == 111 ||
           id == 660 || id == 745 || id == 1331 || id == 1933;
}
static bool isSpeedPortal(int id) {
    return id == 200 || id == 201 || id == 202 || id == 203 || id == 1334;
}
static bool isSizePortal(int id) {
    return id == 99 || id == 101;
}
static bool isOtherPortal(int id) {
    return id == 286 || id == 287 || id == 45 || id == 46;
}

static int modeIndex(int id) {
    switch (id) {
        case 13: return 1;
        case 47: return 2;
        case 111: return 3;
        case 660: return 4;
        case 745: return 5;
        case 1331: return 6;
        case 1933: return 7;
        default: return 0;
    }
}
static int speedIndex(int id) {
    switch (id) {
        case 200: return 0;
        case 202: return 2;
        case 203: return 3;
        case 1334: return 4;
        default: return 1;
    }
}

static HudStyle modeStyle(int id) {
    switch (id) {
        case 13:   return {"Ship",   {255, 80, 200}};
        case 47:   return {"Ball",   {255, 60, 60}};
        case 111:  return {"UFO",    {255, 210, 0}};
        case 660:  return {"Wave",   {60, 160, 255}};
        case 745:  return {"Robot",  {200, 200, 200}};
        case 1331: return {"Spider", {170, 90, 255}};
        case 1933: return {"Swing",  {255, 140, 60}};
        default:   return {"Cube",   {255, 170, 0}};
    }
}
static HudStyle speedStyle(int id) {
    switch (id) {
        case 200:  return {"0.5x", {255, 150, 0}};
        case 202:  return {"2x",   {60, 255, 100}};
        case 203:  return {"3x",   {255, 80, 200}};
        case 1334: return {"4x",   {255, 60, 60}};
        default:   return {"1x",   {60, 160, 255}};
    }
}
static HudStyle sizeStyle(int id) {
    if (id == 101) return {"Mini", {255, 80, 200}};
    return {"Normal", {60, 255, 100}};
}

// blocks keys like 1,2,3,4 everywhere while previewing
class $modify(PreviewKeys, CCKeyboardDispatcher) {
    bool dispatchKeyboardMSG(
        enumKeyCodes key, bool down, bool repeat, double timestamp
    ) {
        if (previewViewActive() || previewLocked()) {
            bool allowed = key == enumKeyCodes::KEY_Escape ||
                           key == enumKeyCodes::KEY_Control ||
                           key == enumKeyCodes::KEY_Shift ||
                           key == enumKeyCodes::KEY_Alt;
            if (!allowed) return true;
        }
        return CCKeyboardDispatcher::dispatchKeyboardMSG(
            key, down, repeat, timestamp
        );
    }
};

class $modify(PreviewInfoLayer, LevelInfoLayer) {
    bool init(GJGameLevel* level, bool challenge) {
        if (!LevelInfoLayer::init(level, challenge)) return false;

        g_previewMode = false;
        g_pickingStart = false;
        g_practicing = false;
        g_startPos = nullptr;

        // magnifying glass icon (falls back to a round "P" if missing)
        CCNode* sprite = safeFrameSprite("gj_findBtn_001.png");
        if (!sprite) {
            auto label = CCLabelBMFont::create("P", "bigFont.fnt");
            sprite = CircleButtonSprite::create(label);
        }
        auto button = CCMenuItemSpriteExtra::create(
            sprite, this, menu_selector(PreviewInfoLayer::onPreview)
        );

        auto sideMenu = this->getChildByID("left-side-menu");
        if (sideMenu) {
            sideMenu->addChild(button);
            sideMenu->updateLayout();
        } else {
            auto winSize = CCDirector::get()->getWinSize();
            auto menu = CCMenu::create();
            menu->addChild(button);
            menu->setPosition({winSize.width - 40.f, 40.f});
            this->addChild(menu);
        }
        return true;
    }

    void onPreview(CCObject*) {
        if (m_level->m_levelString.empty()) {
            FLAlertLayer::create(
                "Preview",
                "The level is still loading. Wait a moment and try again.",
                "OK"
            )->show();
            return;
        }
        g_infoLayer = this;
        g_previewMode = true;
        auto scene = LevelEditorLayer::scene(m_level, false);
        CCDirector::get()->pushScene(CCTransitionFade::create(0.5f, scene));
    }

    // used by the preview's play button: presses this screen's own Play
    void autoPlay(float) {
        this->onPlay(nullptr);
    }
};

class $modify(PreviewEditorUI, EditorUI) {
    struct Fields {
        CCMenu* ui = nullptr;
        CCMenu* stopMenu = nullptr;
        CCLabelBMFont* hint = nullptr;
        CCSprite* hudOvals[3] = {nullptr, nullptr, nullptr};
        CCLabelBMFont* hudLabels[3] = {nullptr, nullptr, nullptr};
        CCPoint savedPos = {0.f, 0.f};
        float savedScale = 1.f;

        // cached level info
        std::vector<PortalInfo> portals;
        std::vector<CCPoint> coins;
        std::vector<Ref<GameObject>> triggers;
        int builtCount = -1;
        int coinIndex = 0;
        bool homeSet = false;
        CCPoint homePos = {0.f, 0.f};
        float homeScale = 1.f;

        // practice / respawn
        bool userStop = false;
        bool respawnQueued = false;
        float graceTimer = 0.f;
    };

    bool init(LevelEditorLayer* layer) {
        if (!EditorUI::init(layer)) return false;
        if (!g_previewMode) return true;

        // hide every normal editor button and toolbar
        for (auto child : CCArrayExt<CCNode*>(this->getChildren())) {
            child->setVisible(false);
        }

        auto winSize = CCDirector::get()->getWinSize();
        float top = winSize.height;

        auto ui = CCMenu::create();
        ui->setPosition({0.f, 0.f});

        // ---- title (top center) ----
        auto title = CCLabelBMFont::create("Level Preview", "goldFont.fnt");
        title->setScale(0.7f);
        title->setPosition({winSize.width / 2.f, top - 20.f});
        ui->addChild(title);

        // ---- round X close button (top left) ----
        CCNode* closeSprite = safeFrameSprite("GJ_closeBtn_001.png");
        if (!closeSprite) {
            auto xLabel = CCLabelBMFont::create("X", "bigFont.fnt");
            closeSprite = CircleButtonSprite::create(xLabel);
        }
        auto closeButton = CCMenuItemSpriteExtra::create(
            closeSprite, this,
            menu_selector(PreviewEditorUI::onPreviewBack)
        );
        closeButton->setPosition({40.f, top - 30.f});
        ui->addChild(closeButton);

        // ---- one column of round buttons under the X ----
        const float colX = 40.f;
        const float rowStart = top - 85.f;
        const float rowGap = 50.f;

        // practice
        auto practiceSprite = CircleButtonSprite::createWithSpriteFrameName(
            "GJ_practiceBtn_001.png", 0.6f,
            CircleBaseColor::Green, CircleBaseSize::Medium
        );
        auto practiceButton = CCMenuItemSpriteExtra::create(
            practiceSprite, this,
            menu_selector(PreviewEditorUI::onPracticePick)
        );
        practiceButton->setPosition({colX, rowStart});
        ui->addChild(practiceButton);

        // coins
        auto coinSprite = CircleButtonSprite::createWithSpriteFrameName(
            "secretCoin_01_001.png", 0.9f,
            CircleBaseColor::Green, CircleBaseSize::Medium
        );
        auto coinButton = CCMenuItemSpriteExtra::create(
            coinSprite, this,
            menu_selector(PreviewEditorUI::onCoinNext)
        );
        coinButton->setPosition({colX, rowStart - rowGap});
        ui->addChild(coinButton);

        // play the real level (the green play button from the level screen)
        CCNode* playSprite = safeFrameSprite("GJ_playBtn2_001.png");
        bool playIsPlainIcon = playSprite != nullptr;
        if (!playSprite) {
            auto playLabel = CCLabelBMFont::create(">", "bigFont.fnt");
            playSprite = CircleButtonSprite::create(
                playLabel, CircleBaseColor::Green, CircleBaseSize::Medium
            );
        }
        auto playButton = CCMenuItemSpriteExtra::create(
            playSprite, this,
            menu_selector(PreviewEditorUI::onStartLevel)
        );
        if (playIsPlainIcon) playButton->setScale(0.4f);
        playButton->setPosition({colX, rowStart - rowGap * 2.f});
        ui->addChild(playButton);

        // ---- hint (bottom center) ----
        auto hint = CCLabelBMFont::create(
            "Tap where you want to start", "bigFont.fnt"
        );
        hint->setScale(0.5f);
        hint->setPosition({winSize.width / 2.f, 40.f});
        hint->setVisible(false);
        ui->addChild(hint);

        // ---- top-right display: gamemode, speed, size ----
        auto hud = CCNode::create();
        hud->setPosition({winSize.width - 62.f, top - 52.f});

        auto hudBg = CCScale9Sprite::create("square02_001.png");
        hudBg->setContentSize({110.f, 70.f});
        hudBg->setOpacity(110);
        hud->addChild(hudBg, -1);

        for (int i = 0; i < 3; i++) {
            float y = 20.f - i * 20.f;

            auto oval = safeFrameSprite("d_circle_01_001.png");
            if (oval) {
                oval->setScaleX(0.12f);
                oval->setScaleY(0.3f);
                oval->setPosition({-42.f, y});
                hud->addChild(oval);
            }
            m_fields->hudOvals[i] = oval;

            auto label = CCLabelBMFont::create("-", "bigFont.fnt");
            label->setScale(0.4f);
            label->setAnchorPoint({0.f, 0.5f});
            label->setPosition({-30.f, y});
            hud->addChild(label);
            m_fields->hudLabels[i] = label;
        }
        ui->addChild(hud);

        this->addChild(ui, 100);
        m_fields->ui = ui;
        m_fields->hint = hint;

        // ---- stop button (only while practicing, same spot as the X) ----
        auto stopMenu = CCMenu::create();
        stopMenu->setPosition({0.f, 0.f});
        auto stopButton = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Stop"), this,
            menu_selector(PreviewEditorUI::onPreviewStop)
        );
        stopButton->setPosition({50.f, top - 25.f});
        stopMenu->addChild(stopButton);
        stopMenu->setVisible(false);
        this->addChild(stopMenu, 100);
        m_fields->stopMenu = stopMenu;

        this->schedule(schedule_selector(PreviewEditorUI::hideClutter));
        this->schedule(schedule_selector(PreviewEditorUI::updateHud), 0.1f);
        return true;
    }

    // the game re-shows its UI after playing, so hide it again
    void showUI(bool show) {
        EditorUI::showUI(show);
        if (!g_previewMode) return;
        this->hideEditorButtons();
    }

    void hideEditorButtons() {
        auto f = m_fields.self();
        for (auto child : CCArrayExt<CCNode*>(this->getChildren())) {
            if (child == f->ui || child == f->stopMenu) continue;
            child->setVisible(false);
        }
    }

    // runs every frame: keeps the view clean and handles respawning
    void hideClutter(float dt) {
        if (!g_previewMode) return;
        auto f = m_fields.self();

        // remember where the view started (used by the coin button reset)
        if (!f->homeSet) {
            auto layer = m_editorLayer->m_objectLayer;
            f->homePos = layer->getPosition();
            f->homeScale = layer->getScale();
            f->homeSet = true;
        }

        this->buildCaches();

        // show the "All" editor layer, no grid, no editor buttons
        m_editorLayer->m_currentLayer = -1;
        m_editorLayer->m_drawGridLayer->setVisible(false);
        this->hideEditorButtons();

        // practicing: if the run ended and you didn't press Stop, you died
        if (g_practicing) {
            if (f->graceTimer > 0.f) {
                f->graceTimer -= dt;
            } else if (!f->userStop && !f->respawnQueued &&
                       m_editorLayer->m_playbackMode != PlaybackMode::Playing) {
                this->queueRespawn();
            }
        }

        // hide trigger icons, both while looking around and while practicing
        for (auto& obj : f->triggers) {
            obj->setVisible(false);
        }
    }

    // finds portals, coins and triggers (only when the level changed)
    void buildCaches() {
        auto f = m_fields.self();
        int count = m_editorLayer->m_objects->count();
        if (count == 0 || count == f->builtCount) return;
        f->builtCount = count;

        f->portals.clear();
        f->coins.clear();
        f->triggers.clear();
        for (auto obj : CCArrayExt<GameObject*>(m_editorLayer->m_objects)) {
            int id = obj->m_objectID;
            if (id == 142 || id == 1329) {
                f->coins.push_back(obj->getPosition());
            }
            if (isModePortal(id) || isSpeedPortal(id) ||
                isSizePortal(id) || isOtherPortal(id)) {
                f->portals.push_back({obj->getPositionX(), id});
            }
            if (obj->m_isTrigger) {
                f->triggers.push_back(obj);
            }
        }
        std::sort(f->portals.begin(), f->portals.end(),
            [](PortalInfo const& a, PortalInfo const& b) { return a.x < b.x; });
        std::sort(f->coins.begin(), f->coins.end(),
            [](CCPoint const& a, CCPoint const& b) { return a.x < b.x; });
    }

    // works out gamemode, speed, size, dual and mirror at a spot in the level
    LevelState stateAt(float x) {
        auto f = m_fields.self();
        LevelState st;

        // start with the level's own starting settings
        auto ls = m_editorLayer->m_levelSettings;
        if (ls) {
            static const int modeIds[] = {
                12, 13, 47, 111, 660, 745, 1331, 1933
            };
            int m = ls->m_startMode;
            if (m >= 0 && m < 8) st.mode = modeIds[m];

            switch (ls->m_startSpeed) {
                case Speed::Slow:    st.speed = 200; break;
                case Speed::Fast:    st.speed = 202; break;
                case Speed::Faster:  st.speed = 203; break;
                case Speed::Fastest: st.speed = 1334; break;
                default:             st.speed = 201; break;
            }
            if (ls->m_startMini) st.size = 101;
            st.dual = ls->m_startDual;
            st.flip = ls->m_isFlipped;
        }

        // then apply every portal to the left of that spot
        for (auto const& p : f->portals) {
            if (p.x > x) break;
            if (isModePortal(p.id)) st.mode = p.id;
            else if (isSpeedPortal(p.id)) st.speed = p.id;
            else if (isSizePortal(p.id)) st.size = p.id;
            else if (p.id == 286) st.dual = true;
            else if (p.id == 287) st.dual = false;
            else if (p.id == 45) st.flip = true;
            else if (p.id == 46) st.flip = false;
        }
        return st;
    }

    // updates the top-right gamemode / speed / size display
    void updateHud(float) {
        if (!previewViewActive()) return;
        this->buildCaches();

        auto f = m_fields.self();
        auto layer = m_editorLayer->m_objectLayer;
        auto winSize = CCDirector::get()->getWinSize();

        // the spot in the level at the middle of your screen
        float centerX = (winSize.width / 2.f - layer->getPositionX())
                        / layer->getScale();

        auto st = this->stateAt(centerX);

        HudStyle rows[3] = {
            modeStyle(st.mode), speedStyle(st.speed), sizeStyle(st.size)
        };
        for (int i = 0; i < 3; i++) {
            f->hudLabels[i]->setString(rows[i].text);
            if (f->hudOvals[i]) f->hudOvals[i]->setColor(rows[i].color);
        }
    }

    // play button: go back to the level screen, then press its Play button
    // (so quitting the level returns to the level screen like normal)
    void onStartLevel(CCObject*) {
        if (!previewViewActive()) return;
        if (!g_infoLayer) return;

        Ref<LevelInfoLayer> info = g_infoLayer;
        g_infoLayer = nullptr;
        g_previewMode = false;
        g_pickingStart = false;
        g_practicing = false;
        g_startPos = nullptr;

        info->scheduleOnce(schedule_selector(PreviewInfoLayer::autoPlay), 0.3f);
        CCDirector::get()->popScene();
    }

    // coin button: glide to coin 1, 2, 3, then back to the start
    void onCoinNext(CCObject*) {
        auto f = m_fields.self();
        if (!previewViewActive()) return;
        this->buildCaches();

        if (f->coins.empty()) {
            FLAlertLayer::create(
                "Coins", "No coins found in this level.", "OK"
            )->show();
            return;
        }

        auto layer = m_editorLayer->m_objectLayer;
        auto winSize = CCDirector::get()->getWinSize();
        CCPoint center = {winSize.width / 2.f, winSize.height / 2.f};

        int maxCoins = std::min<int>(3, f->coins.size());
        layer->stopAllActions();

        if (f->coinIndex < maxCoins) {
            // move so the coin ends up in the middle of the screen
            auto coin = f->coins[f->coinIndex];
            auto target = center - coin * layer->getScale();
            layer->runAction(CCEaseInOut::create(
                CCMoveTo::create(0.7f, target), 2.f
            ));
            f->coinIndex++;
        } else {
            // reset back to where the preview started
            layer->runAction(CCEaseInOut::create(
                CCMoveTo::create(0.7f, f->homePos), 2.f
            ));
            layer->runAction(CCEaseInOut::create(
                CCScaleTo::create(0.7f, f->homeScale), 2.f
            ));
            f->coinIndex = 0;
        }
    }

    // places a start position and starts practicing right away
    void startPracticeAt(CCPoint pos) {
        this->buildCaches();
        auto st = this->stateAt(pos.x);

        auto obj = m_editorLayer->createObject(31, pos, false);
        g_startPos = obj;

        // give the start position what the level is like at that spot
        auto startObj = static_cast<StartPosObject*>(obj);
        auto s = startObj->m_startSettings;
        if (s) {
            static const Speed speedValues[] = {
                Speed::Slow, Speed::Normal, Speed::Fast,
                Speed::Faster, Speed::Fastest
            };
            s->m_startMode = modeIndex(st.mode);
            s->m_startSpeed = speedValues[speedIndex(st.speed)];
            s->m_startMini = (st.size == 101);
            s->m_startDual = st.dual;
            s->m_isFlipped = st.flip;
        }

        this->onPlaytest(nullptr);
    }

    void onPreviewBack(CCObject*) {
        g_previewMode = false;
        g_pickingStart = false;
        g_practicing = false;
        g_startPos = nullptr;
        g_infoLayer = nullptr;
        CCDirector::get()->popScene();

        // the editor silences the menu song, so start it again
        FMODAudioEngine::sharedEngine()->playMusic(
            "menuLoop.mp3", true, 1.0f, 0
        );
    }

    void onPracticePick(CCObject*) {
        g_pickingStart = !g_pickingStart;
        m_fields->hint->setVisible(g_pickingStart);
    }

    // Stop button: ends practice for real (no respawn)
    void onPreviewStop(CCObject*) {
        auto f = m_fields.self();
        if (m_editorLayer->m_playbackMode == PlaybackMode::Playing) {
            f->userStop = true;
            this->onStopPlaytest(nullptr);
            f->userStop = false;
        } else {
            this->finishPractice();
        }
    }

    void queueRespawn() {
        auto f = m_fields.self();
        if (f->respawnQueued) return;
        f->respawnQueued = true;
        this->scheduleOnce(schedule_selector(PreviewEditorUI::doRespawn), 0.5f);
    }

    void doRespawn(float) {
        auto f = m_fields.self();
        f->respawnQueued = false;
        if (!g_previewMode || !g_practicing || !g_startPos) return;
        this->onPlaytest(nullptr);  // restarts from the start position
    }

    // practice is really over: clean up and go back to looking around
    void finishPractice() {
        auto f = m_fields.self();
        this->unschedule(schedule_selector(PreviewEditorUI::doRespawn));
        f->respawnQueued = false;
        g_practicing = false;

        if (g_startPos) {
            m_editorLayer->removeObject(g_startPos, true);
            g_startPos = nullptr;
        }

        auto layer = m_editorLayer->m_objectLayer;
        layer->setScale(f->savedScale);
        layer->setPosition(f->savedPos);

        f->ui->setVisible(true);
        f->stopMenu->setVisible(false);
        f->hint->setVisible(false);
        g_pickingStart = false;
    }

    void onPlaytest(CCObject* sender) {
        if (!g_previewMode) return EditorUI::onPlaytest(sender);
        auto f = m_fields.self();

        auto layer = m_editorLayer->m_objectLayer;
        layer->stopAllActions();

        // remember the view only on the first start, not on respawns
        if (!g_practicing) {
            f->savedPos = layer->getPosition();
            f->savedScale = layer->getScale();
        }

        EditorUI::onPlaytest(sender);

        g_practicing = true;
        f->graceTimer = 0.5f;
        f->ui->setVisible(false);
        f->stopMenu->setVisible(true);
    }

    void onStopPlaytest(CCObject* sender) {
        EditorUI::onStopPlaytest(sender);
        if (!g_previewMode) return;
        auto f = m_fields.self();

        // stopped without pressing Stop = you died, so respawn
        if (g_practicing && !f->userStop) {
            this->queueRespawn();
            return;
        }
        this->finishPractice();
    }

    void keyDown(enumKeyCodes key, double timestamp) {
        if (g_previewMode && g_practicing) {
            if (key == enumKeyCodes::KEY_Escape) {
                this->onPreviewStop(nullptr);
                return;
            }
            // between dying and respawning, ignore keys
            if (previewLocked()) return;
            return EditorUI::keyDown(key, timestamp);
        }
        if (!previewViewActive()) return EditorUI::keyDown(key, timestamp);
        if (key == enumKeyCodes::KEY_Escape) {
            this->onPreviewBack(nullptr);
        }
    }

    bool ccTouchBegan(CCTouch* touch, CCEvent* event) {
        if (previewLocked()) return true;
        if (!previewViewActive()) return EditorUI::ccTouchBegan(touch, event);
        m_editorLayer->m_objectLayer->stopAllActions();
        g_touchStart = touch->getLocation();
        return true;
    }

    void ccTouchMoved(CCTouch* touch, CCEvent* event) {
        if (previewLocked()) return;
        if (!previewViewActive()) return EditorUI::ccTouchMoved(touch, event);
        auto delta = touch->getLocation() - touch->getPreviousLocation();
        auto layer = m_editorLayer->m_objectLayer;
        layer->setPosition(layer->getPosition() + delta);
    }

    void ccTouchEnded(CCTouch* touch, CCEvent* event) {
        if (previewLocked()) return;
        if (!previewViewActive()) return EditorUI::ccTouchEnded(touch, event);

        // a short tap (not a drag) while picking a start point
        if (g_pickingStart &&
            ccpDistance(touch->getLocation(), g_touchStart) < 10.f) {
            auto pos = m_editorLayer->m_objectLayer
                ->convertToNodeSpace(touch->getLocation());
            g_pickingStart = false;
            m_fields->hint->setVisible(false);
            this->startPracticeAt(pos);
        }
    }

    void zoomView(float factor) {
        auto layer = m_editorLayer->m_objectLayer;
        auto winSize = CCDirector::get()->getWinSize();
        CCPoint center = {winSize.width / 2.f, winSize.height / 2.f};

        float oldScale = layer->getScale();
        float newScale = std::clamp(oldScale * factor, 0.15f, 3.f);

        CCPoint local = (center - layer->getPosition()) / oldScale;
        layer->setScale(newScale);
        layer->setPosition(center - local * newScale);
    }

    bool scrollWheel(float y, float x) {
        if (previewLocked()) return true;
        if (!previewViewActive()) return EditorUI::scrollWheel(y, x);

        m_editorLayer->m_objectLayer->stopAllActions();

        bool ctrl = CCDirector::get()
                        ->getKeyboardDispatcher()
                        ->getControlKeyPressed();
        if (ctrl) {
            this->zoomView(y > 0 ? 0.9f : 1.1f);
        } else {
            auto layer = m_editorLayer->m_objectLayer;
            layer->setPosition(
                layer->getPosition() + CCPoint{-x * 2.f, y * 2.f}
            );
        }
        return true;
    }
};
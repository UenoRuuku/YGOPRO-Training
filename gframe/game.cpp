#include "duel_view.h"
#include "replay_effect_text.h"
#include "config.h"
#include "game.h"
#include "resource_manager.h"
#include "training_setup.h"
#include "CGUITTFont.h"
#include "file_system.h"
#include "image_manager.h"
#include "data_manager.h"
#include "deck_manager.h"
#include "sound_manager.h"
#include "materials.h"
#include "duelclient.h"
#include "netserver.h"
#include "single_mode.h"
#include <algorithm>
#include <thread>
#include <chrono>
#include <sstream>
#include <map>
#include <set>
#include <cwchar>

void ClickButton(irr::gui::IGUIElement* btn);

#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#else
#include <spawn.h>
#ifdef __APPLE__
#include <crt_externs.h>
#define GetEnviron() (*_NSGetEnviron())
#else
extern char **environ;
#define GetEnviron() environ
#endif
#endif
#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

#if defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2) || \
	defined(__x86_64__) || defined(_M_X64) || defined(__x86_64) || defined(_M_AMD64)
	#include <immintrin.h>
	#define CPU_PAUSE() _mm_pause()
#elif defined(_M_ARM) || defined(_M_ARM64) || defined(__arm__) || defined(__aarch64__)
    #if defined(_MSC_VER)
        #include <intrin.h>
        #define CPU_PAUSE() __yield()
    #else
        #define CPU_PAUSE() __asm__ __volatile__("yield" ::: "memory")
    #endif
#else
	#define CPU_PAUSE() ((void)0)
#endif

namespace ygo {

constexpr uint32_t kTrainingHandCards[TRAINING_HAND_CHECKBOX_COUNT] = {
	84192580, // 欢聚友伴·抖抖海月水母
	42141493, // 欢聚友伴·茸茸长尾山雀
	23434538, // 增殖的G
	10045474, // 无限泡影 A
	10045474, // 无限泡影 B
	10045474, // 无限泡影 C
	14558127, // 灰流丽
	59438930, // 幽鬼兔
	27204311, // 原始生命态 尼比鲁
};

Game* mainGame;

void DuelInfo::Clear() {
	isStarted = false;
	isInDuel = false;
	isFinished = false;
	isReplay = false;
	isReplaySkiping = false;
	isFirst = false;
	isTag = false;
	isSingleMode = false;
	is_shuffling = false;
	tag_player[0] = false;
	tag_player[1] = false;
	isReplaySwapped = false;
	lp[0] = 0;
	lp[1] = 0;
	start_lp = 0;
	duel_rule = 0;
	turn = 0;
	curMsg = 0;
	hostname[0] = 0;
	clientname[0] = 0;
	hostname_tag[0] = 0;
	clientname_tag[0] = 0;
	strLP[0][0] = 0;
	strLP[1][0] = 0;
	player_type = 0;
	time_player = 0;
	time_limit = 0;
	time_left[0] = 0;
	time_left[1] = 0;
}

bool Game::Initialize() {
	LoadConfig("system.conf");
	LoadConfig("load-once.conf");
	irr::SIrrlichtCreationParameters params{};
	params.AntiAlias = gameConf.antialias;
	if(gameConf.use_d3d)
		params.DriverType = irr::video::EDT_DIRECT3D9;
	else
		params.DriverType = irr::video::EDT_OPENGL;
	params.WindowSize = videoExporting?irr::core::dimension2du(960,640):irr::core::dimension2du(gameConf.window_width,gameConf.window_height);
    if(videoExporting) {params.DriverType=irr::video::EDT_OPENGL;params.AntiAlias=0;gameConf.use_d3d=false;gameConf.window_maximized=false;}
	device = irr::createDeviceEx(params);
#ifdef __APPLE__
	FixMacOSBundleWorkingDirectory();
#endif
	if(!device) {
		ErrorLog("Failed to create Irrlicht Engine device!");
		return false;
	}
#ifndef _DEBUG
	device->getLogger()->setLogLevel(irr::ELOG_LEVEL::ELL_ERROR);
#endif
	deckManager.LoadLFList();
	if(gameConf.default_lflist >= (int)deckManager._lfList.size() || gameConf.default_lflist < 0)
		gameConf.default_lflist = 0;
	driver = device->getVideoDriver();
	driver->setTextureCreationFlag(irr::video::ETCF_CREATE_MIP_MAPS, false);
	driver->setTextureCreationFlag(irr::video::ETCF_OPTIMIZED_FOR_QUALITY, true);
	imageManager.SetDevice(device);
	if(!imageManager.Initial()) {
		ErrorLog("Failed to load textures!");
		return false;
	}
	dataManager.IrrFileSystem = device->getFileSystem();
	if(!dataManager.LoadDB(resources.LogicPath("cards.cdb").c_str())) {
		std::string errmsg = "Failed to load card database (cards.cdb)! ";
		errmsg.append(dataManager.errmsg);
		ErrorLog(errmsg.c_str());
		return false;
	}
	if(!dataManager.LoadStrings(resources.LogicPath("strings.conf").c_str())) {
		ErrorLog("Failed to load strings!");
		return false;
	}
    for(auto& db : resources.ExpansionFiles(".cdb")) {
        if(!dataManager.LoadDB(db.c_str())) { ErrorLog(dataManager.errmsg); return false; }
    }
    for(auto& conf : resources.ExpansionFiles(".conf")) dataManager.LoadStrings(conf.c_str());
    std::string resourceError;
    if(!resources.VisitArchiveFiles(".cdb",[](irr::io::IReadFile* reader,const std::string&) {
        reader->grab();return dataManager.LoadDB(reader);
    },resourceError) || !resources.VisitArchiveFiles(".conf",[](irr::io::IReadFile* reader,const std::string&) {
        reader->grab();return dataManager.LoadStrings(reader);
    },resourceError)) { ErrorLog(resourceError.c_str());return false; }
    // Apply bundled training UI strings over the original card strings.
    dataManager.LoadStrings("strings.conf");
	LoadExpansions();
	env = device->getGUIEnvironment();
	numFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 16);
	if(!numFont) {
		const char* numFontPaths[] = {
			"./fonts/numFont.ttf",
			"./fonts/numFont.ttc",
			"./fonts/numFont.otf",
			"C:/Windows/Fonts/arialbd.ttf",
			"/usr/share/fonts/truetype/DroidSansFallbackFull.ttf",
			"/usr/share/fonts/opentype/noto/NotoSansCJK-Bold.ttc",
			"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Bold.ttc",
			"/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc",
			"/System/Library/Fonts/SFNSTextCondensed-Bold.otf",
			"/System/Library/Fonts/SFNS.ttf",
		};
		for(auto path : numFontPaths) {
			BufferIO::CopyString(path, gameConf.numfont);
			numFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 16);
			if(numFont)
				break;
		}
	}
	textFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, gameConf.textfontsize);
	if(!textFont) {
		const char* textFontPaths[] = {
			"./fonts/textFont.ttf",
			"./fonts/textFont.ttc",
			"./fonts/textFont.otf",
			"C:/Windows/Fonts/msyh.ttc",
			"C:/Windows/Fonts/msyh.ttf",
			"C:/Windows/Fonts/simsun.ttc",
			"C:/Windows/Fonts/YuGothM.ttc",
			"C:/Windows/Fonts/meiryo.ttc",
			"C:/Windows/Fonts/msgothic.ttc",
			"/usr/share/fonts/truetype/DroidSansFallbackFull.ttf",
			"/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
			"/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
			"/System/Library/Fonts/PingFang.ttc",
			"/System/Library/Fonts/STHeiti Medium.ttc",
		};
		for(auto path : textFontPaths) {
			BufferIO::CopyString(path, gameConf.textfont);
			textFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, gameConf.textfontsize);
			if(textFont)
				break;
		}
	}
	if(!numFont || !textFont) {
		wchar_t fpath[1024]{};
		FileSystem::TraversalDir(L"./fonts", [&fpath](const wchar_t* name, bool isdir) {
			if(!isdir && (IsExtension(name, L".ttf") || IsExtension(name, L".ttc") || IsExtension(name, L".otf"))) {
				myswprintf(fpath, L"./fonts/%ls", name);
			}
		});
		if(fpath[0] == 0) {
			ErrorLog("No fonts found! Please place appropriate font file in the fonts directory, or edit system.conf manually.");
			return false;
		}
		if(!numFont) {
			BufferIO::EncodeUTF8(fpath, gameConf.numfont);
			numFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 16);
		}
		if(!textFont) {
			BufferIO::EncodeUTF8(fpath, gameConf.textfont);
			textFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, gameConf.textfontsize);
		}
	}
	if(!numFont || !textFont) {
		ErrorLog("Failed to load font(s)!");
		return false;
	}
	adFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 12);
	lpcFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 48);
	guiFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, gameConf.textfontsize);
    replayEffectFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, std::max(9,(int)(gameConf.textfontsize*.8f)));
    replayBodyFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, std::max(9,(int)(gameConf.textfontsize*.68f)));
	smgr = device->getSceneManager();
	device->setWindowCaption(L"YGO-PRO-Training");
	device->setResizable(true);
	if(gameConf.window_maximized)
		device->maximizeWindow();
#ifdef _WIN32
	irr::video::SExposedVideoData exposedData = driver->getExposedVideoData();
	if(gameConf.use_d3d)
		hWnd = reinterpret_cast<HWND>(exposedData.D3D9.HWnd);
	else
		hWnd = reinterpret_cast<HWND>(exposedData.OpenGLWin32.HWnd);
#endif
	SetWindowsIcon();
	//main menu
	wchar_t strbuf[256];
	myswprintf(strbuf, L"YGO-PRO-Training");
	wMainMenu = env->addWindow(irr::core::rect<irr::s32>(370, 180, 650, 400), false, strbuf);
	wMainMenu->getCloseButton()->setVisible(false);
	btnLanMode = env->addButton(irr::core::rect<irr::s32>(10, 30, 270, 60), wMainMenu, BUTTON_LAN_MODE, dataManager.GetSysString(1200));
	btnSingleMode = env->addButton(irr::core::rect<irr::s32>(10, 65, 270, 95), wMainMenu, BUTTON_SINGLE_MODE, dataManager.GetSysString(1201));
	btnReplayMode = env->addButton(irr::core::rect<irr::s32>(10, 100, 270, 130), wMainMenu, BUTTON_REPLAY_MODE, dataManager.GetSysString(1202));
	btnLanMode->setVisible(false);
	btnSingleMode->setVisible(false);
	btnTrainingMode = env->addButton(irr::core::rect<irr::s32>(10, 30, 270, 60), wMainMenu, BUTTON_TRAINING_MODE, L"训练模式");
	btnDeckEdit = env->addButton(irr::core::rect<irr::s32>(10, 65, 270, 95), wMainMenu, BUTTON_DECK_EDIT, dataManager.GetSysString(1204));
	btnResourceSettings = env->addButton(irr::core::rect<irr::s32>(10, 135, 270, 165), wMainMenu, BUTTON_RESOURCE_SETTINGS, L"\u8d44\u6e90\u8bbe\u7f6e");
	btnModeExit = env->addButton(irr::core::rect<irr::s32>(10, 170, 270, 200), wMainMenu, BUTTON_MODE_EXIT, dataManager.GetSysString(1210));
	//lan mode
	wLanWindow = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1200));
	wLanWindow->getCloseButton()->setVisible(false);
	wLanWindow->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1220), irr::core::rect<irr::s32>(10, 30, 220, 50), false, false, wLanWindow);
	ebNickName = env->addEditBox(gameConf.nickname, irr::core::rect<irr::s32>(110, 25, 450, 50), true, wLanWindow);
	ebNickName->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	lstHostList = env->addListBox(irr::core::rect<irr::s32>(10, 60, 570, 320), wLanWindow, LISTBOX_LAN_HOST, true);
	lstHostList->setItemHeight(18);
	btnLanRefresh = env->addButton(irr::core::rect<irr::s32>(240, 325, 340, 350), wLanWindow, BUTTON_LAN_REFRESH, dataManager.GetSysString(1217));
	env->addStaticText(dataManager.GetSysString(1221), irr::core::rect<irr::s32>(10, 360, 220, 380), false, false, wLanWindow);
	ebJoinHost = env->addEditBox(gameConf.lasthost, irr::core::rect<irr::s32>(110, 355, 350, 380), true, wLanWindow);
	ebJoinHost->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	ebJoinPort = env->addEditBox(gameConf.lastport, irr::core::rect<irr::s32>(360, 355, 420, 380), true, wLanWindow);
	ebJoinPort->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1222), irr::core::rect<irr::s32>(10, 390, 220, 410), false, false, wLanWindow);
	ebJoinPass = env->addEditBox(gameConf.roompass, irr::core::rect<irr::s32>(110, 385, 420, 410), true, wLanWindow);
	ebJoinPass->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnJoinHost = env->addButton(irr::core::rect<irr::s32>(460, 355, 570, 380), wLanWindow, BUTTON_JOIN_HOST, dataManager.GetSysString(1223));
	btnJoinCancel = env->addButton(irr::core::rect<irr::s32>(460, 385, 570, 410), wLanWindow, BUTTON_JOIN_CANCEL, dataManager.GetSysString(1212));
	btnCreateHost = env->addButton(irr::core::rect<irr::s32>(460, 25, 570, 50), wLanWindow, BUTTON_CREATE_HOST, dataManager.GetSysString(1224));
	//create host
	wCreateHost = env->addWindow(irr::core::rect<irr::s32>(320, 100, 700, 520), false, dataManager.GetSysString(1224));
	wCreateHost->getCloseButton()->setVisible(false);
	wCreateHost->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1226), irr::core::rect<irr::s32>(20, 30, 220, 50), false, false, wCreateHost);
	cbHostLFlist = env->addComboBox(irr::core::rect<irr::s32>(140, 25, 300, 50), wCreateHost);
	for(unsigned int i = 0; i < deckManager._lfList.size(); ++i)
		cbHostLFlist->addItem(deckManager._lfList[i].listName.c_str(), deckManager._lfList[i].hash);
	cbHostLFlist->setSelected(gameConf.use_lflist ? gameConf.default_lflist : cbHostLFlist->getItemCount() - 1);
	env->addStaticText(dataManager.GetSysString(1225), irr::core::rect<irr::s32>(20, 60, 220, 80), false, false, wCreateHost);
	cbRule = env->addComboBox(irr::core::rect<irr::s32>(140, 55, 300, 80), wCreateHost);
	cbRule->setMaxSelectionRows(10);
	cbRule->addItem(dataManager.GetSysString(1481));
	cbRule->addItem(dataManager.GetSysString(1482));
	cbRule->addItem(dataManager.GetSysString(1483));
	cbRule->addItem(dataManager.GetSysString(1484));
	cbRule->addItem(dataManager.GetSysString(1485));
	cbRule->addItem(dataManager.GetSysString(1486));
	switch(gameConf.defaultOT) {
	case 1:
		cbRule->setSelected(0);
		break;
	case 2:
		cbRule->setSelected(1);
		break;
	case 4:
		cbRule->setSelected(3);
		break;
	case 8:
		cbRule->setSelected(2);
		break;
	default:
		cbRule->setSelected(5);
		break;
	}	
	env->addStaticText(dataManager.GetSysString(1227), irr::core::rect<irr::s32>(20, 90, 220, 110), false, false, wCreateHost);
	cbMatchMode = env->addComboBox(irr::core::rect<irr::s32>(140, 85, 300, 110), wCreateHost);
	cbMatchMode->addItem(dataManager.GetSysString(1244));
	cbMatchMode->addItem(dataManager.GetSysString(1245));
	cbMatchMode->addItem(dataManager.GetSysString(1246));
	env->addStaticText(dataManager.GetSysString(1237), irr::core::rect<irr::s32>(20, 120, 320, 140), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 180);
	ebTimeLimit = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 115, 220, 140), true, wCreateHost);
	ebTimeLimit->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1228), irr::core::rect<irr::s32>(20, 150, 320, 170), false, false, wCreateHost);
	env->addStaticText(dataManager.GetSysString(1236), irr::core::rect<irr::s32>(20, 180, 220, 200), false, false, wCreateHost);
	cbDuelRule = env->addComboBox(irr::core::rect<irr::s32>(140, 175, 300, 200), wCreateHost);
	cbDuelRule->addItem(dataManager.GetSysString(1260));
	cbDuelRule->addItem(dataManager.GetSysString(1261));
	cbDuelRule->addItem(dataManager.GetSysString(1262));
	cbDuelRule->addItem(dataManager.GetSysString(1263));
	cbDuelRule->addItem(dataManager.GetSysString(1264));
	cbDuelRule->setSelected(gameConf.default_rule - 1);
	chkNoCheckDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(20, 210, 170, 230), wCreateHost, -1, dataManager.GetSysString(1229));
	chkNoShuffleDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(180, 210, 360, 230), wCreateHost, -1, dataManager.GetSysString(1230));
	env->addStaticText(dataManager.GetSysString(1231), irr::core::rect<irr::s32>(20, 240, 320, 260), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 8000);
	ebStartLP = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 235, 220, 260), true, wCreateHost);
	ebStartLP->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1232), irr::core::rect<irr::s32>(20, 270, 320, 290), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 5);
	ebStartHand = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 265, 220, 290), true, wCreateHost);
	ebStartHand->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1233), irr::core::rect<irr::s32>(20, 300, 320, 320), false, false, wCreateHost);
	myswprintf(strbuf, L"%d", 1);
	ebDrawCount = env->addEditBox(strbuf, irr::core::rect<irr::s32>(140, 295, 220, 320), true, wCreateHost);
	ebDrawCount->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1234), irr::core::rect<irr::s32>(10, 360, 220, 380), false, false, wCreateHost);
	ebServerName = env->addEditBox(gameConf.gamename, irr::core::rect<irr::s32>(110, 355, 250, 380), true, wCreateHost);
	ebServerName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	env->addStaticText(dataManager.GetSysString(1235), irr::core::rect<irr::s32>(10, 390, 220, 410), false, false, wCreateHost);
	ebServerPass = env->addEditBox(L"", irr::core::rect<irr::s32>(110, 385, 250, 410), true, wCreateHost);
	ebServerPass->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnHostConfirm = env->addButton(irr::core::rect<irr::s32>(260, 355, 370, 380), wCreateHost, BUTTON_HOST_CONFIRM, dataManager.GetSysString(1211));
	btnHostCancel = env->addButton(irr::core::rect<irr::s32>(260, 385, 370, 410), wCreateHost, BUTTON_HOST_CANCEL, dataManager.GetSysString(1212));
	//host(single)
	wHostPrepare = env->addWindow(irr::core::rect<irr::s32>(270, 120, 750, 440), false, dataManager.GetSysString(1250));
	wHostPrepare->getCloseButton()->setVisible(false);
	wHostPrepare->setVisible(false);
	btnHostPrepDuelist = env->addButton(irr::core::rect<irr::s32>(10, 30, 110, 55), wHostPrepare, BUTTON_HP_DUELIST, dataManager.GetSysString(1251));
	for(int i = 0; i < 2; ++i) {
		stHostPrepDuelist[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(40, 65 + i * 25, 240, 85 + i * 25), true, false, wHostPrepare);
		btnHostPrepKick[i] = env->addButton(irr::core::rect<irr::s32>(10, 65 + i * 25, 30, 85 + i * 25), wHostPrepare, BUTTON_HP_KICK, L"X");
		chkHostPrepReady[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(250, 65 + i * 25, 270, 85 + i * 25), wHostPrepare, CHECKBOX_HP_READY, L"");
		chkHostPrepReady[i]->setEnabled(false);
	}
	for(int i = 2; i < 4; ++i) {
		stHostPrepDuelist[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(40, 75 + i * 25, 240, 95 + i * 25), true, false, wHostPrepare);
		btnHostPrepKick[i] = env->addButton(irr::core::rect<irr::s32>(10, 75 + i * 25, 30, 95 + i * 25), wHostPrepare, BUTTON_HP_KICK, L"X");
		chkHostPrepReady[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(250, 75 + i * 25, 270, 95 + i * 25), wHostPrepare, CHECKBOX_HP_READY, L"");
		chkHostPrepReady[i]->setEnabled(false);
	}
	btnHostPrepOB = env->addButton(irr::core::rect<irr::s32>(10, 180, 110, 205), wHostPrepare, BUTTON_HP_OBSERVER, dataManager.GetSysString(1252));
	myswprintf(strbuf, L"%ls%d", dataManager.GetSysString(1253), 0);
	stHostPrepOB = env->addStaticText(strbuf, irr::core::rect<irr::s32>(10, 285, 270, 305), false, false, wHostPrepare);
	stHostPrepRule = env->addStaticText(L"", irr::core::rect<irr::s32>(280, 30, 460, 230), false, true, wHostPrepare);
	env->addStaticText(dataManager.GetSysString(1254), irr::core::rect<irr::s32>(10, 210, 110, 230), false, false, wHostPrepare);
	cbCategorySelect = env->addComboBox(irr::core::rect<irr::s32>(10, 230, 138, 255), wHostPrepare, COMBOBOX_HP_CATEGORY);
	cbCategorySelect->setMaxSelectionRows(10);
	cbDeckSelect = env->addComboBox(irr::core::rect<irr::s32>(142, 230, 340, 255), wHostPrepare);
	cbDeckSelect->setMaxSelectionRows(10);
	btnHostPrepReady = env->addButton(irr::core::rect<irr::s32>(170, 180, 270, 205), wHostPrepare, BUTTON_HP_READY, dataManager.GetSysString(1218));
	btnHostPrepNotReady = env->addButton(irr::core::rect<irr::s32>(170, 180, 270, 205), wHostPrepare, BUTTON_HP_NOTREADY, dataManager.GetSysString(1219));
	btnHostPrepNotReady->setVisible(false);
	btnHostPrepStart = env->addButton(irr::core::rect<irr::s32>(230, 280, 340, 305), wHostPrepare, BUTTON_HP_START, dataManager.GetSysString(1215));
	btnHostPrepCancel = env->addButton(irr::core::rect<irr::s32>(350, 280, 460, 305), wHostPrepare, BUTTON_HP_CANCEL, dataManager.GetSysString(1210));
	//img
	wCardImg = env->addStaticText(L"", irr::core::rect<irr::s32>(1, 1, 1 + CARD_IMG_WIDTH + 20, 1 + CARD_IMG_HEIGHT + 18), true, false, 0, -1, true);
	wCardImg->setBackgroundColor(0xc0c0c0c0);
	wCardImg->setVisible(false);
	imgCard = env->addImage(irr::core::rect<irr::s32>(10, 9, 10 + CARD_IMG_WIDTH, 9 + CARD_IMG_HEIGHT), wCardImg);
	showingcode = 0;
	imgCard->setScaleImage(true);
	imgCard->setUseAlphaChannel(true);
	//phase
	wPhase = env->addStaticText(L"", irr::core::rect<irr::s32>(480, 310, 855, 330));
	wPhase->setVisible(false);
	btnPhaseStatus = env->addButton(irr::core::rect<irr::s32>(0, 0, 50, 20), wPhase, BUTTON_PHASE, L"");
	btnPhaseStatus->setIsPushButton(true);
	btnPhaseStatus->setPressed(true);
	btnPhaseStatus->setVisible(false);
	btnBP = env->addButton(irr::core::rect<irr::s32>(160, 0, 210, 20), wPhase, BUTTON_BP, L"\xff22\xff30");
	btnBP->setVisible(false);
	btnM2 = env->addButton(irr::core::rect<irr::s32>(160, 0, 210, 20), wPhase, BUTTON_M2, L"\xff2d\xff12");
	btnM2->setVisible(false);
	btnEP = env->addButton(irr::core::rect<irr::s32>(320, 0, 370, 20), wPhase, BUTTON_EP, L"\xff25\xff30");
	btnEP->setVisible(false);
	//tab
	wInfos = env->addTabControl(irr::core::rect<irr::s32>(1, 275, 301, 639), 0, true);
	wInfos->setTabExtraWidth(16);
	wInfos->setVisible(false);
	//info
	irr::gui::IGUITab* tabInfo = wInfos->addTab(dataManager.GetSysString(1270));
	stName = env->addStaticText(L"", irr::core::rect<irr::s32>(10, 10, 287, 32), true, false, tabInfo, -1, false);
	stName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 37, 296, 60), false, true, tabInfo, -1, false);
	stInfo->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stDataInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 60, 296, 83), false, true, tabInfo, -1, false);
	stDataInfo->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stSetName = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 83, 296, 106), false, true, tabInfo, -1, false);
	stSetName->setOverrideColor(irr::video::SColor(255, 0, 0, 255));
	stText = env->addStaticText(L"", irr::core::rect<irr::s32>(15, 106, 287, 324), false, true, tabInfo, -1, false);
	scrCardText = env->addScrollBar(false, irr::core::rect<irr::s32>(267, 106, 287, 324), tabInfo, SCROLL_CARDTEXT);
	scrCardText->setLargeStep(1);
	scrCardText->setSmallStep(1);
	scrCardText->setVisible(false);
    replayEffectPanel=env->addTab({15,106,262,324},tabInfo);
    replayEffectPanel->setDrawBackground(false);
    replayEffectPanel->setVisible(false);
    stReplayEffect=env->addStaticText(L"",{0,0,247,1},false,false,replayEffectPanel);
    stReplayBody=env->addStaticText(L"",{0,0,247,1},false,false,replayEffectPanel);
	//log
	irr::gui::IGUITab* tabLog = wInfos->addTab(dataManager.GetSysString(1271));
	lstLog = env->addListBox(irr::core::rect<irr::s32>(10, 10, 290, 290), tabLog, LISTBOX_LOG, false);
	lstLog->setItemHeight(18);
	btnClearLog = env->addButton(irr::core::rect<irr::s32>(160, 300, 260, 325), tabLog, BUTTON_CLEAR_LOG, dataManager.GetSysString(1272));
	//helper
	irr::gui::IGUITab* _tabHelper = wInfos->addTab(dataManager.GetSysString(1298));
	_tabHelper->setRelativePosition(irr::core::recti(16, 49, 299, 362));
	tabHelper = env->addWindow(irr::core::recti(0, 0, 250, 300), false, L"", _tabHelper);
	tabHelper->setDrawTitlebar(false);
	tabHelper->getCloseButton()->setVisible(false);
	tabHelper->setDrawBackground(false);
	tabHelper->setDraggable(false);
	scrTabHelper = env->addScrollBar(false, irr::core::rect<irr::s32>(252, 0, 272, 300), _tabHelper, SCROLL_TAB_HELPER);
	scrTabHelper->setLargeStep(1);
	scrTabHelper->setSmallStep(1);
	scrTabHelper->setVisible(false);
	int posX = 0;
	int posY = 0;
	int chkBoxLabelWidth = 520;
	chkMAutoPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1274));
	chkMAutoPos->setChecked(gameConf.chkMAutoPos != 0);
	posY += 30;
	chkSTAutoPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1278));
	chkSTAutoPos->setChecked(gameConf.chkSTAutoPos != 0);
	posY += 30;
	chkRandomPos = env->addCheckBox(false, irr::core::rect<irr::s32>(posX + 20, posY, posX + 20 + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1275));
	chkRandomPos->setChecked(gameConf.chkRandomPos != 0);
	posY += 30;
	chkAutoChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1276));
	chkAutoChain->setChecked(gameConf.chkAutoChain != 0);
	posY += 30;
	chkWaitChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1277));
	chkWaitChain->setChecked(gameConf.chkWaitChain != 0);
	posY += 30;
	chkDefaultShowChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1354));
	chkDefaultShowChain->setChecked(gameConf.chkDefaultShowChain != 0);
	posY += 30;
	chkQuickAnimation = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, CHECKBOX_QUICK_ANIMATION, dataManager.GetSysString(1299));
	chkQuickAnimation->setChecked(gameConf.quick_animation != 0);
	posY += 30;
	chkDrawSingleChain = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, CHECKBOX_DRAW_SINGLE_CHAIN, dataManager.GetSysString(1287));
	chkDrawSingleChain->setChecked(gameConf.draw_single_chain != 0);
	posY += 30;
	chkAutoSaveReplay = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabHelper, -1, dataManager.GetSysString(1366));
	chkAutoSaveReplay->setChecked(gameConf.auto_save_replay != 0);
	elmTabHelperLast = chkAutoSaveReplay;
	//system
	irr::gui::IGUITab* _tabSystem = wInfos->addTab(dataManager.GetSysString(1273));
	_tabSystem->setRelativePosition(irr::core::recti(16, 49, 299, 362));
	tabSystem = env->addWindow(irr::core::recti(0, 0, 250, 300), false, L"", _tabSystem);
	tabSystem->setDrawTitlebar(false);
	tabSystem->getCloseButton()->setVisible(false);
	tabSystem->setDrawBackground(false);
	tabSystem->setDraggable(false);
	scrTabSystem = env->addScrollBar(false, irr::core::rect<irr::s32>(252, 0, 272, 300), _tabSystem, SCROLL_TAB_SYSTEM);
	scrTabSystem->setLargeStep(1);
	scrTabSystem->setSmallStep(1);
	scrTabSystem->setVisible(false);
	posY = 0;
	chkIgnore1 = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_DISABLE_CHAT, dataManager.GetSysString(1290));
	chkIgnore1->setChecked(gameConf.chkIgnore1 != 0);
	posY += 30;
	chkIgnore2 = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1291));
	chkIgnore2->setChecked(gameConf.chkIgnore2 != 0);
	posY += 30;
	chkHidePlayerName = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_HIDE_PLAYER_NAME, dataManager.GetSysString(1289));
	chkHidePlayerName->setChecked(gameConf.hide_player_name != 0);
	posY += 30;
	chkIgnoreDeckChanges = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1357));
	chkIgnoreDeckChanges->setChecked(gameConf.chkIgnoreDeckChanges != 0);
	posY += 30;
	chkAutoSearch = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_AUTO_SEARCH, dataManager.GetSysString(1358));
	chkAutoSearch->setChecked(gameConf.auto_search_limit >= 0);
	posY += 30;
	chkMultiKeywords = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_MULTI_KEYWORDS, dataManager.GetSysString(1378));
	chkMultiKeywords->setChecked(gameConf.search_multiple_keywords > 0);
	posY += 30;
	chkPreferExpansionScript = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_PREFER_EXPANSION, dataManager.GetSysString(1379));
	chkPreferExpansionScript->setChecked(gameConf.prefer_expansion_script != 0);
	posY += 30;
	chkSwapYesNoButton = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_SWAP_YES_NO_BUTTON, dataManager.GetSysString(1388));
	chkSwapYesNoButton->setChecked(gameConf.swap_yes_no_button);
	posY += 30;
	chkResizeSelectWindow = env->addCheckBox(gameConf.resize_select_window, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, CHECKBOX_RESIZE_SELECT_WINDOW, dataManager.GetSysString(1387));
	posY += 30;
	env->addStaticText(dataManager.GetSysString(1282), irr::core::rect<irr::s32>(posX + 23, posY + 3, posX + 110, posY + 28), false, false, tabSystem);
	btnWinResizeS = env->addButton(irr::core::rect<irr::s32>(posX + 115, posY, posX + 145, posY + 25), tabSystem, BUTTON_WINDOW_RESIZE_S, dataManager.GetSysString(1283));
	btnWinResizeM = env->addButton(irr::core::rect<irr::s32>(posX + 150, posY, posX + 180, posY + 25), tabSystem, BUTTON_WINDOW_RESIZE_M, dataManager.GetSysString(1284));
	btnWinResizeL = env->addButton(irr::core::rect<irr::s32>(posX + 185, posY, posX + 215, posY + 25), tabSystem, BUTTON_WINDOW_RESIZE_L, dataManager.GetSysString(1285));
	btnWinResizeXL = env->addButton(irr::core::rect<irr::s32>(posX + 220, posY, posX + 250, posY + 25), tabSystem, BUTTON_WINDOW_RESIZE_XL, dataManager.GetSysString(1286));
	posY += 30;
	chkResizePopupMenu = env->addCheckBox(gameConf.resize_popup_menu > 0, irr::core::rect<irr::s32>(posX, posY, posX + 110, posY + 25), tabSystem, CHECKBOX_RESIZE_POPUP_MENU, dataManager.GetSysString(1386));
	scrResizePopupMenu = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_RESIZE_POPUP_MENU);
	scrResizePopupMenu->setMax(5);
	scrResizePopupMenu->setMin(1);
	scrResizePopupMenu->setPos(gameConf.resize_popup_menu > 0 ? gameConf.resize_popup_menu : 3);
	scrResizePopupMenu->setLargeStep(1);
	scrResizePopupMenu->setSmallStep(1);
	posY += 30;
	chkLFlist = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + 110, posY + 25), tabSystem, CHECKBOX_LFLIST, dataManager.GetSysString(1288));
	chkLFlist->setChecked(gameConf.use_lflist);
	cbLFlist = env->addComboBox(irr::core::rect<irr::s32>(posX + 115, posY, posX + 250, posY + 25), tabSystem, COMBOBOX_LFLIST);
	cbLFlist->setMaxSelectionRows(6);
	for(unsigned int i = 0; i < deckManager._lfList.size(); ++i)
		cbLFlist->addItem(deckManager._lfList[i].listName.c_str());
	cbLFlist->setEnabled(gameConf.use_lflist);
	cbLFlist->setSelected(gameConf.use_lflist ? gameConf.default_lflist : cbLFlist->getItemCount() - 1);
	posY += 30;
	chkEnableSound = env->addCheckBox(gameConf.enable_sound, irr::core::rect<irr::s32>(posX, posY, posX + 120, posY + 25), tabSystem, -1, dataManager.GetSysString(1279));
	chkEnableSound->setChecked(gameConf.enable_sound);
	scrSoundVolume = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_VOLUME);
	scrSoundVolume->setMax(100);
	scrSoundVolume->setMin(0);
	scrSoundVolume->setPos(gameConf.sound_volume);
	scrSoundVolume->setLargeStep(1);
	scrSoundVolume->setSmallStep(1);
	posY += 30;
	chkEnableMusic = env->addCheckBox(gameConf.enable_music, irr::core::rect<irr::s32>(posX, posY, posX + 120, posY + 25), tabSystem, CHECKBOX_ENABLE_MUSIC, dataManager.GetSysString(1280));
	chkEnableMusic->setChecked(gameConf.enable_music);
	scrMusicVolume = env->addScrollBar(true, irr::core::rect<irr::s32>(posX + 115, posY + 4, posX + 250, posY + 21), tabSystem, SCROLL_VOLUME);
	scrMusicVolume->setMax(100);
	scrMusicVolume->setMin(0);
	scrMusicVolume->setPos(gameConf.music_volume);
	scrMusicVolume->setLargeStep(1);
	scrMusicVolume->setSmallStep(1);
	posY += 30;
	chkMusicMode = env->addCheckBox(false, irr::core::rect<irr::s32>(posX, posY, posX + chkBoxLabelWidth, posY + 25), tabSystem, -1, dataManager.GetSysString(1281));
	chkMusicMode->setChecked(gameConf.music_mode != 0);
	elmTabSystemLast = chkMusicMode;
	//
	wHand = env->addWindow(irr::core::rect<irr::s32>(500, 450, 825, 605), false, L"");
	wHand->getCloseButton()->setVisible(false);
	wHand->setDraggable(false);
	wHand->setDrawTitlebar(false);
	wHand->setVisible(false);
	for(int i = 0; i < 3; ++i) {
		btnHand[i] = env->addButton(irr::core::rect<irr::s32>(10 + 105 * i, 10, 105 + 105 * i, 144), wHand, BUTTON_HAND1 + i, L"");
		btnHand[i]->setImage(imageManager.tHand[i]);
		btnHand[i]->setUseAlphaChannel(true);
	}
	//
	wFTSelect = env->addWindow(irr::core::rect<irr::s32>(550, 240, 780, 340), false, L"");
	wFTSelect->getCloseButton()->setVisible(false);
	wFTSelect->setVisible(false);
	btnFirst = env->addButton(irr::core::rect<irr::s32>(10, 30, 220, 55), wFTSelect, BUTTON_FIRST, dataManager.GetSysString(100));
	btnSecond = env->addButton(irr::core::rect<irr::s32>(10, 60, 220, 85), wFTSelect, BUTTON_SECOND, dataManager.GetSysString(101));
	//message (310)
	wMessage = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, dataManager.GetSysString(1216));
	wMessage->getCloseButton()->setVisible(false);
	wMessage->setVisible(false);
	stMessage =  env->addStaticText(L"", irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wMessage, -1, false);
	stMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	btnMsgOK = env->addButton(irr::core::rect<irr::s32>(130, 105, 220, 130), wMessage, BUTTON_MSG_OK, dataManager.GetSysString(1211));
	//auto fade message (310)
	wACMessage = env->addWindow(irr::core::rect<irr::s32>(490, 240, 840, 300), false, L"");
	wACMessage->getCloseButton()->setVisible(false);
	wACMessage->setVisible(false);
	wACMessage->setDrawBackground(false);
	stACMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 350, 60), true, true, wACMessage, -1, true);
	stACMessage->setBackgroundColor(0xc0c0c0ff);
	stACMessage->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	//yes/no (310)
	wQuery = env->addWindow(irr::core::rect<irr::s32>(395, 170, 935, 430), false, dataManager.GetSysString(560));
	wQuery->getCloseButton()->setVisible(false);
	wQuery->setVisible(false);
	stQMessage =  env->addStaticText(L"", irr::core::rect<irr::s32>(20, 30, 520, 204), false, true, wQuery, -1, false);
	stQMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	btnYes = env->addButton(irr::core::rect<irr::s32>(145, 216, 245, 248), wQuery, BUTTON_YES, dataManager.GetSysString(1213));
	btnNo = env->addButton(irr::core::rect<irr::s32>(295, 216, 395, 248), wQuery, BUTTON_NO, dataManager.GetSysString(1214));
	//surrender yes/no (310)
	wSurrender = env->addWindow(irr::core::rect<irr::s32>(490, 200, 840, 340), false, dataManager.GetSysString(560));
	wSurrender->getCloseButton()->setVisible(false);
	wSurrender->setVisible(false);
	stSurrenderMessage = env->addStaticText(dataManager.GetSysString(1359), irr::core::rect<irr::s32>(20, 20, 350, 100), false, true, wSurrender, -1, false);
	stSurrenderMessage->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	btnSurrenderYes = env->addButton(irr::core::rect<irr::s32>(100, 105, 150, 130), wSurrender, BUTTON_SURRENDER_YES, dataManager.GetSysString(1213));
	btnSurrenderNo = env->addButton(irr::core::rect<irr::s32>(200, 105, 250, 130), wSurrender, BUTTON_SURRENDER_NO, dataManager.GetSysString(1214));
	//options (310)
	wOptions = env->addWindow(irr::core::rect<irr::s32>(395, 170, 935, 430), false, L"");
	wOptions->getCloseButton()->setVisible(false);
	wOptions->setVisible(false);
	stOptions = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 30, 520, 204), false, true, wOptions, -1, false);
	stOptions->setTextAlignment(irr::gui::EGUIA_UPPERLEFT, irr::gui::EGUIA_CENTER);
	btnOptionOK = env->addButton(irr::core::rect<irr::s32>(210, 216, 330, 248), wOptions, BUTTON_OPTION_OK, dataManager.GetSysString(1211));
	btnOptionp = env->addButton(irr::core::rect<irr::s32>(20, 216, 80, 248), wOptions, BUTTON_OPTION_PREV, L"<<<");
	btnOptionn = env->addButton(irr::core::rect<irr::s32>(460, 216, 520, 248), wOptions, BUTTON_OPTION_NEXT, L">>>");
	for(int i = 0; i < 5; ++i) {
		btnOption[i] = env->addButton(irr::core::rect<irr::s32>(10, 30 + 40 * i, 530, 60 + 40 * i), wOptions, BUTTON_OPTION_0 + i, L"");
	}
	scrOption = env->addScrollBar(false, irr::core::rect<irr::s32>(540, 30, 555, 220), wOptions, SCROLL_OPTION_SELECT);
	scrOption->setLargeStep(1);
	scrOption->setSmallStep(1);
	scrOption->setMin(0);
	//pos select
	wPosSelect = env->addWindow(irr::core::rect<irr::s32>(425, 210, 900, 399), false, dataManager.GetSysString(561));
	wPosSelect->getCloseButton()->setVisible(false);
	wPosSelect->setVisible(false);
	btnPSAU = env->addButton(irr::core::rect<irr::s32>(27, 35, 164, 172), wPosSelect, BUTTON_POS_AU);
	btnPSAU->setUseAlphaChannel(true);
	btnPSAD = env->addButton(irr::core::rect<irr::s32>(27, 35, 164, 172), wPosSelect, BUTTON_POS_AD);
	btnPSAD->setUseAlphaChannel(true);
	btnFacedownImgInfo[btnPSAD] = {0, false};
	btnPSAD->setVisible(false); // PSAD = PoSition Attack face-Down, is not allowed in the rules, so the width of wPosSelect only support 3 buttons
	btnPSDU = env->addButton(irr::core::rect<irr::s32>(169, 35, 306, 172), wPosSelect, BUTTON_POS_DU);
	btnPSDU->setUseAlphaChannel(true);
	btnPSDD = env->addButton(irr::core::rect<irr::s32>(311, 35, 448, 172), wPosSelect, BUTTON_POS_DD);
	btnPSDD->setUseAlphaChannel(true);
	btnFacedownImgInfo[btnPSDD] = {0, true};
	//card select
	wCardSelect = env->addWindow(irr::core::rect<irr::s32>(320, 100, 1000, 400), false, L"");
	wCardSelect->getCloseButton()->setVisible(false);
	wCardSelect->setVisible(false);
	for(int i = 0; i < 5; ++i) {
		stCardPos[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(30 + 125 * i, 30, 150 + 125 * i, 50), true, false, wCardSelect, -1, true);
		stCardPos[i]->setBackgroundColor(CARD_LIST_DEFAULT_BACKGROUND_COLOR);
		stCardPos[i]->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		btnCardSelect[i] = env->addButton(irr::core::rect<irr::s32>(30 + 125 * i, 55, 150 + 125 * i, 225), wCardSelect, BUTTON_CARD_0 + i);
		btnCardSelect[i]->setUseAlphaChannel(true);
	}
	scrCardList = env->addScrollBar(true, irr::core::rect<irr::s32>(30, 235, 650, 255), wCardSelect, SCROLL_CARD_SELECT);
	btnSelectOK = env->addButton(irr::core::rect<irr::s32>(300, 265, 380, 290), wCardSelect, BUTTON_CARD_SEL_OK, dataManager.GetSysString(1211));
	//card display
	wCardDisplay = env->addWindow(irr::core::rect<irr::s32>(320, 100, 1000, 400), false, L"");
	wCardDisplay->getCloseButton()->setVisible(false);
	wCardDisplay->setVisible(false);
	for(int i = 0; i < 5; ++i) {
		stDisplayPos[i] = env->addStaticText(L"", irr::core::rect<irr::s32>(30 + 125 * i, 30, 150 + 125 * i, 50), true, false, wCardDisplay, -1, true);
		stDisplayPos[i]->setBackgroundColor(CARD_LIST_DEFAULT_BACKGROUND_COLOR);
		stDisplayPos[i]->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
		btnCardDisplay[i] = env->addButton(irr::core::rect<irr::s32>(30 + 125 * i, 55, 150 + 125 * i, 225), wCardDisplay, BUTTON_DISPLAY_0 + i);
		btnCardDisplay[i]->setUseAlphaChannel(true);
	}
	scrDisplayList = env->addScrollBar(true, irr::core::rect<irr::s32>(30, 235, 650, 255), wCardDisplay, SCROLL_CARD_DISPLAY);
	btnDisplayOK = env->addButton(irr::core::rect<irr::s32>(300, 265, 380, 290), wCardDisplay, BUTTON_CARD_DISP_OK, dataManager.GetSysString(1211));
	//announce number
	wANNumber = env->addWindow(irr::core::rect<irr::s32>(550, 180, 780, 430), false, L"");
	wANNumber->getCloseButton()->setVisible(false);
	wANNumber->setVisible(false);
	cbANNumber =  env->addComboBox(irr::core::rect<irr::s32>(40, 30, 190, 50), wANNumber, -1);
	cbANNumber->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	for(int i = 0; i < 12; ++i) {
		myswprintf(strbuf, L"%d", i + 1);
		btnANNumber[i] = env->addButton(irr::core::rect<irr::s32>(20 + 50 * (i % 4), 40 + 50 * (i / 4), 60 + 50 * (i % 4), 80 + 50 * (i / 4)), wANNumber, BUTTON_ANNUMBER_1 + i, strbuf);
		btnANNumber[i]->setIsPushButton(true);
	}
	btnANNumberOK = env->addButton(irr::core::rect<irr::s32>(80, 60, 150, 85), wANNumber, BUTTON_ANNUMBER_OK, dataManager.GetSysString(1211));
	//announce card
	wANCard = env->addWindow(irr::core::rect<irr::s32>(510, 120, 820, 420), false, L"");
	wANCard->getCloseButton()->setVisible(false);
	wANCard->setVisible(false);
	ebANCard = env->addEditBox(L"", irr::core::rect<irr::s32>(20, 25, 290, 45), true, wANCard, EDITBOX_ANCARD);
	ebANCard->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	lstANCard = env->addListBox(irr::core::rect<irr::s32>(20, 50, 290, 265), wANCard, LISTBOX_ANCARD, true);
	btnANCardOK = env->addButton(irr::core::rect<irr::s32>(110, 270, 200, 295), wANCard, BUTTON_ANCARD_OK, dataManager.GetSysString(1211));
	//announce attribute
	wANAttribute = env->addWindow(irr::core::rect<irr::s32>(500, 200, 830, 285), false, dataManager.GetSysString(562));
	wANAttribute->getCloseButton()->setVisible(false);
	wANAttribute->setVisible(false);
	for (int i = 0; i < ATTRIBUTES_COUNT; ++i)
		chkAttribute[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(10 + (i % 4) * 80, 25 + (i / 4) * 25, 90 + (i % 4) * 80, 50 + (i / 4) * 25),
			wANAttribute, CHECK_ATTRIBUTE, dataManager.GetSysString(DataManager::STRING_ID_ATTRIBUTE + i));
	//announce race
	wANRace = env->addWindow(irr::core::rect<irr::s32>(480, 200, 850, 410), false, dataManager.GetSysString(563));
	wANRace->getCloseButton()->setVisible(false);
	wANRace->setVisible(false);
	for (int i = 0; i < RACES_COUNT; ++i)
		chkRace[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(10 + (i % 4) * 90, 25 + (i / 4) * 25, 100 + (i % 4) * 90, 50 + (i / 4) * 25),
			wANRace, CHECK_RACE, dataManager.GetSysString(DataManager::STRING_ID_RACE + i));
	//selection hint
	stHintMsg = env->addStaticText(L"", irr::core::rect<irr::s32>(500, 60, 820, 90), true, false, 0, -1, false);
	stHintMsg->setBackgroundColor(0xc0ffffff);
	stHintMsg->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stHintMsg->setVisible(false);
	//cmd menu
	wCmdMenu = env->addWindow(irr::core::rect<irr::s32>(10, 10, 110, 179), false, L"");
	wCmdMenu->setDrawTitlebar(false);
	wCmdMenu->setVisible(false);
	wCmdMenu->getCloseButton()->setVisible(false);
	btnActivate = env->addButton(irr::core::rect<irr::s32>(1, 1, 99, 21), wCmdMenu, BUTTON_CMD_ACTIVATE, dataManager.GetSysString(1150));
	btnSummon = env->addButton(irr::core::rect<irr::s32>(1, 22, 99, 42), wCmdMenu, BUTTON_CMD_SUMMON, dataManager.GetSysString(1151));
	btnSPSummon = env->addButton(irr::core::rect<irr::s32>(1, 43, 99, 63), wCmdMenu, BUTTON_CMD_SPSUMMON, dataManager.GetSysString(1152));
	btnMSet = env->addButton(irr::core::rect<irr::s32>(1, 64, 99, 84), wCmdMenu, BUTTON_CMD_MSET, dataManager.GetSysString(1153));
	btnSSet = env->addButton(irr::core::rect<irr::s32>(1, 85, 99, 105), wCmdMenu, BUTTON_CMD_SSET, dataManager.GetSysString(1153));
	btnRepos = env->addButton(irr::core::rect<irr::s32>(1, 106, 99, 126), wCmdMenu, BUTTON_CMD_REPOS, dataManager.GetSysString(1154));
	btnAttack = env->addButton(irr::core::rect<irr::s32>(1, 127, 99, 147), wCmdMenu, BUTTON_CMD_ATTACK, dataManager.GetSysString(1157));
	btnShowList = env->addButton(irr::core::rect<irr::s32>(1, 148, 99, 168), wCmdMenu, BUTTON_CMD_SHOWLIST, dataManager.GetSysString(1158));
	btnOperation = env->addButton(irr::core::rect<irr::s32>(1, 169, 99, 189), wCmdMenu, BUTTON_CMD_ACTIVATE, dataManager.GetSysString(1161));
	btnReset = env->addButton(irr::core::rect<irr::s32>(1, 190, 99, 210), wCmdMenu, BUTTON_CMD_RESET, dataManager.GetSysString(1162));
	//deck edit
	wDeckEdit = env->addStaticText(L"", irr::core::rect<irr::s32>(309, 5, 605, 130), true, false, 0, -1, true);
	wDeckEdit->setVisible(false);
	btnManageDeck = env->addButton(irr::core::rect<irr::s32>(225, 5, 290, 30), wDeckEdit, BUTTON_MANAGE_DECK, dataManager.GetSysString(1328));
	//deck manage
	wDeckManage = env->addWindow(irr::core::rect<irr::s32>(310, 135, 800, 515), false, dataManager.GetSysString(1460), 0, WINDOW_DECK_MANAGE);
	wDeckManage->setVisible(false);
	lstCategories = env->addListBox(irr::core::rect<irr::s32>(10, 30, 140, 370), wDeckManage, LISTBOX_CATEGORIES, true);
	lstDecks = env->addListBox(irr::core::rect<irr::s32>(150, 30, 340, 370), wDeckManage, LISTBOX_DECKS, true);
	posY = 30;
	btnNewCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_NEW_CATEGORY, dataManager.GetSysString(1461));
	posY += 35;
	btnRenameCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_RENAME_CATEGORY, dataManager.GetSysString(1462));
	posY += 35;
	btnDeleteCategory = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_DELETE_CATEGORY, dataManager.GetSysString(1463));
	posY += 35;
	btnNewDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_NEW_DECK, dataManager.GetSysString(1464));
	posY += 35;
	btnRenameDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_RENAME_DECK, dataManager.GetSysString(1465));
	posY += 35;
	btnDMDeleteDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_DELETE_DECK_DM, dataManager.GetSysString(1466));
	posY += 35;
	btnMoveDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_MOVE_DECK, dataManager.GetSysString(1467));
	posY += 35;
	btnCopyDeck = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_COPY_DECK, dataManager.GetSysString(1468));
	posY += 35;
	btnImportDeckCode = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_IMPORT_DECK_CODE, dataManager.GetSysString(1478));
	posY += 35;
	btnExportDeckCode = env->addButton(irr::core::rect<irr::s32>(350, posY, 480, posY + 25), wDeckManage, BUTTON_EXPORT_DECK_CODE, dataManager.GetSysString(1479));
	//deck manage query
	wDMQuery = env->addWindow(irr::core::rect<irr::s32>(400, 200, 710, 320), false, dataManager.GetSysString(1460));
	wDMQuery->getCloseButton()->setVisible(false);
	wDMQuery->setVisible(false);
	stDMMessage = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 25, 290, 45), false, false, wDMQuery);
	stDMMessage2 = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), false, false, wDMQuery, -1, true);
	stDMMessage2->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	ebDMName = env->addEditBox(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), true, wDMQuery, -1);
	ebDMName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	cbDMCategory = env->addComboBox(irr::core::rect<irr::s32>(20, 50, 290, 70), wDMQuery, -1);
	stDMMessage2->setVisible(false);
	ebDMName->setVisible(false);
	cbDMCategory->setVisible(false);
	cbDMCategory->setMaxSelectionRows(10);
	btnDMOK = env->addButton(irr::core::rect<irr::s32>(70, 80, 140, 105), wDMQuery, BUTTON_DM_OK, dataManager.GetSysString(1211));
	btnDMCancel = env->addButton(irr::core::rect<irr::s32>(170, 80, 240, 105), wDMQuery, BUTTON_DM_CANCEL, dataManager.GetSysString(1212));
	scrPackCards = env->addScrollBar(false, irr::core::recti(775, 161, 795, 629), 0, SCROLL_FILTER);
	scrPackCards->setLargeStep(1);
	scrPackCards->setSmallStep(1);
	scrPackCards->setVisible(false);

	stDBCategory = env->addStaticText(dataManager.GetSysString(1300), irr::core::rect<irr::s32>(10, 9, 100, 29), false, false, wDeckEdit);
	cbDBCategory = env->addComboBox(irr::core::rect<irr::s32>(80, 5, 220, 30), wDeckEdit, COMBOBOX_DBCATEGORY);
	cbDBCategory->setMaxSelectionRows(15);
	stDeck = env->addStaticText(dataManager.GetSysString(1301), irr::core::rect<irr::s32>(10, 39, 100, 59), false, false, wDeckEdit);
	cbDBDecks = env->addComboBox(irr::core::rect<irr::s32>(80, 35, 220, 60), wDeckEdit, COMBOBOX_DBDECKS);
	cbDBDecks->setMaxSelectionRows(15);
	btnSaveDeck = env->addButton(irr::core::rect<irr::s32>(225, 35, 290, 60), wDeckEdit, BUTTON_SAVE_DECK, dataManager.GetSysString(1302));
	ebDeckname = env->addEditBox(L"", irr::core::rect<irr::s32>(80, 65, 220, 90), true, wDeckEdit, -1);
	ebDeckname->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnSaveDeckAs = env->addButton(irr::core::rect<irr::s32>(225, 65, 290, 90), wDeckEdit, BUTTON_SAVE_DECK_AS, dataManager.GetSysString(1303));
	btnDeleteDeck = env->addButton(irr::core::rect<irr::s32>(225, 95, 290, 120), wDeckEdit, BUTTON_DELETE_DECK, dataManager.GetSysString(1308));
	btnShuffleDeck = env->addButton(irr::core::rect<irr::s32>(5, 99, 55, 120), wDeckEdit, BUTTON_SHUFFLE_DECK, dataManager.GetSysString(1307));
	btnSortDeck = env->addButton(irr::core::rect<irr::s32>(60, 99, 110, 120), wDeckEdit, BUTTON_SORT_DECK, dataManager.GetSysString(1305));
	btnClearDeck = env->addButton(irr::core::rect<irr::s32>(115, 99, 165, 120), wDeckEdit, BUTTON_CLEAR_DECK, dataManager.GetSysString(1304));
	btnSideOK = env->addButton(irr::core::rect<irr::s32>(400, 40, 710, 80), 0, BUTTON_SIDE_OK, dataManager.GetSysString(1334));
	btnSideOK->setVisible(false);
	btnSideShuffle = env->addButton(irr::core::rect<irr::s32>(310, 100, 370, 130), 0, BUTTON_SHUFFLE_DECK, dataManager.GetSysString(1307));
	btnSideShuffle->setVisible(false);
	btnSideSort = env->addButton(irr::core::rect<irr::s32>(375, 100, 435, 130), 0, BUTTON_SORT_DECK, dataManager.GetSysString(1305));
	btnSideSort->setVisible(false);
	btnSideReload = env->addButton(irr::core::rect<irr::s32>(440, 100, 500, 130), 0, BUTTON_SIDE_RELOAD, dataManager.GetSysString(1309));
	btnSideReload->setVisible(false);
	//
	scrFilter = env->addScrollBar(false, irr::core::recti(999, 161, 1019, 629), 0, SCROLL_FILTER);
	scrFilter->setLargeStep(10);
	scrFilter->setSmallStep(1);
	scrFilter->setVisible(false);
	//sort type
	wSort = env->addStaticText(L"", irr::core::rect<irr::s32>(930, 132, 1020, 156), true, false, 0, -1, true);
	cbSortType = env->addComboBox(irr::core::rect<irr::s32>(10, 2, 85, 22), wSort, COMBOBOX_SORTTYPE);
	cbSortType->setMaxSelectionRows(10);
	for(int i = 1370; i <= 1373; i++)
		cbSortType->addItem(dataManager.GetSysString(i));
	wSort->setVisible(false);
	//filters
	wFilter = env->addStaticText(L"", irr::core::rect<irr::s32>(610, 5, 1020, 130), true, false, 0, -1, true);
	wFilter->setVisible(false);
	stCategory = env->addStaticText(dataManager.GetSysString(1311), irr::core::rect<irr::s32>(10, 2 + 25 / 6, 70, 22 + 25 / 6), false, false, wFilter);
	cbCardType = env->addComboBox(irr::core::rect<irr::s32>(60, 25 / 6, 120, 20 + 25 / 6), wFilter, COMBOBOX_MAINTYPE);
	cbCardType->addItem(dataManager.GetSysString(1310));
	cbCardType->addItem(dataManager.GetSysString(1312));
	cbCardType->addItem(dataManager.GetSysString(1313));
	cbCardType->addItem(dataManager.GetSysString(1314));
	cbCardType2 = env->addComboBox(irr::core::rect<irr::s32>(125, 25 / 6, 195, 20 + 25 / 6), wFilter, COMBOBOX_SECONDTYPE);
	cbCardType2->setMaxSelectionRows(10);
	cbCardType2->addItem(dataManager.GetSysString(1310), 0);
	stLimit = env->addStaticText(dataManager.GetSysString(1315), irr::core::rect<irr::s32>(205, 2 + 25 / 6, 280, 22 + 25 / 6), false, false, wFilter);
	cbLimit = env->addComboBox(irr::core::rect<irr::s32>(260, 25 / 6, 390, 20 + 25 / 6), wFilter, COMBOBOX_LIMIT);
	cbLimit->setMaxSelectionRows(10);
	cbLimit->addItem(dataManager.GetSysString(1310));
	cbLimit->addItem(dataManager.GetSysString(1316));
	cbLimit->addItem(dataManager.GetSysString(1317));
	cbLimit->addItem(dataManager.GetSysString(1318));
	cbLimit->addItem(dataManager.GetSysString(1481));
	cbLimit->addItem(dataManager.GetSysString(1482));
	cbLimit->addItem(dataManager.GetSysString(1483));
	cbLimit->addItem(dataManager.GetSysString(1484));
	cbLimit->addItem(dataManager.GetSysString(1487));
	cbLimit->addItem(dataManager.GetSysString(1488));
	cbLimit->addItem(dataManager.GetSysString(1485));
	stAttribute = env->addStaticText(dataManager.GetSysString(1319), irr::core::rect<irr::s32>(10, 22 + 50 / 6, 70, 42 + 50 / 6), false, false, wFilter);
	cbAttribute = env->addComboBox(irr::core::rect<irr::s32>(60, 20 + 50 / 6, 195, 40 + 50 / 6), wFilter, COMBOBOX_ATTRIBUTE);
	cbAttribute->setMaxSelectionRows(10);
	cbAttribute->addItem(dataManager.GetSysString(1310), 0);
	for (int i = 0; i < ATTRIBUTES_COUNT; ++i)
		cbAttribute->addItem(dataManager.GetSysString(DataManager::STRING_ID_ATTRIBUTE + i), 0x1U << i);
	stRace = env->addStaticText(dataManager.GetSysString(1321), irr::core::rect<irr::s32>(10, 42 + 75 / 6, 70, 62 + 75 / 6), false, false, wFilter);
	cbRace = env->addComboBox(irr::core::rect<irr::s32>(60, 40 + 75 / 6, 195, 60 + 75 / 6), wFilter, COMBOBOX_RACE);
	cbRace->setMaxSelectionRows(10);
	cbRace->addItem(dataManager.GetSysString(1310), 0);
	for (int i = 0; i < RACES_COUNT; ++i)
		cbRace->addItem(dataManager.GetSysString(DataManager::STRING_ID_RACE + i), 0x1U << i);
	stAttack = env->addStaticText(dataManager.GetSysString(1322), irr::core::rect<irr::s32>(205, 22 + 50 / 6, 280, 42 + 50 / 6), false, false, wFilter);
	ebAttack = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 20 + 50 / 6, 340, 40 + 50 / 6), true, wFilter, EDITBOX_INPUTS);
	ebAttack->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stDefense = env->addStaticText(dataManager.GetSysString(1323), irr::core::rect<irr::s32>(205, 42 + 75 / 6, 280, 62 + 75 / 6), false, false, wFilter);
	ebDefense = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 40 + 75 / 6, 340, 60 + 75 / 6), true, wFilter, EDITBOX_INPUTS);
	ebDefense->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stStar = env->addStaticText(dataManager.GetSysString(1324), irr::core::rect<irr::s32>(10, 62 + 100 / 6, 70, 82 + 100 / 6), false, false, wFilter);
	ebStar = env->addEditBox(L"", irr::core::rect<irr::s32>(60, 60 + 100 / 6, 95, 80 + 100 / 6), true, wFilter, EDITBOX_INPUTS);
	ebStar->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stScale = env->addStaticText(dataManager.GetSysString(1336), irr::core::rect<irr::s32>(105, 62 + 100 / 6, 165, 82 + 100 / 6), false, false, wFilter);
	ebScale = env->addEditBox(L"", irr::core::rect<irr::s32>(155, 60 + 100 / 6, 195, 80 + 100 / 6), true, wFilter, EDITBOX_INPUTS);
	ebScale->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stSearch = env->addStaticText(dataManager.GetSysString(1325), irr::core::rect<irr::s32>(205, 62 + 100 / 6, 280, 82 + 100 / 6), false, false, wFilter);
	ebCardName = env->addEditBox(L"", irr::core::rect<irr::s32>(260, 60 + 100 / 6, 390, 80 + 100 / 6), true, wFilter, EDITBOX_KEYWORD);
	ebCardName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnEffectFilter = env->addButton(irr::core::rect<irr::s32>(345, 20 + 50 / 6, 390, 60 + 75 / 6), wFilter, BUTTON_EFFECT_FILTER, dataManager.GetSysString(1326));
	btnStartFilter = env->addButton(irr::core::rect<irr::s32>(205, 80 + 125 / 6, 390, 100 + 125 / 6), wFilter, BUTTON_START_FILTER, dataManager.GetSysString(1327));
	if(gameConf.separate_clear_button) {
		btnStartFilter->setRelativePosition(irr::core::rect<irr::s32>(260, 80 + 125 / 6, 390, 100 + 125 / 6));
		btnClearFilter = env->addButton(irr::core::rect<irr::s32>(205, 80 + 125 / 6, 255, 100 + 125 / 6), wFilter, BUTTON_CLEAR_FILTER, dataManager.GetSysString(1304));
	}
	wCategories = env->addWindow(irr::core::rect<irr::s32>(600, 55, 1000, 300), false, L"");
	wCategories->getCloseButton()->setVisible(false);
	wCategories->setDrawTitlebar(false);
	wCategories->setDraggable(false);
	wCategories->setVisible(false);
	btnCategoryOK = env->addButton(irr::core::rect<irr::s32>(150, 210, 250, 235), wCategories, BUTTON_CATEGORY_OK, dataManager.GetSysString(1211));
	int catewidth = 0;
	for(int i = 0; i < 32; ++i) {
		irr::core::dimension2d<unsigned int> dtxt = guiFont->getDimension(dataManager.GetSysString(1100 + i));
		if((int)dtxt.Width + 40 > catewidth)
			catewidth = dtxt.Width + 40;
	}
	for(int i = 0; i < 32; ++i)
		chkCategory[i] = env->addCheckBox(false, irr::core::recti(10 + (i % 4) * catewidth, 5 + (i / 4) * 25, 10 + (i % 4 + 1) * catewidth, 5 + (i / 4 + 1) * 25), wCategories, -1, dataManager.GetSysString(1100 + i));
	int wcatewidth = catewidth * 4 + 16;
	wCategories->setRelativePosition(irr::core::rect<irr::s32>(1000 - wcatewidth, 55, 1000, 300));
	btnCategoryOK->setRelativePosition(irr::core::recti(wcatewidth / 2 - 50, 210, wcatewidth / 2 + 50, 235));
	btnMarksFilter = env->addButton(irr::core::rect<irr::s32>(60, 80 + 125 / 6, 195, 100 + 125 / 6), wFilter, BUTTON_MARKS_FILTER, dataManager.GetSysString(1374));
	wLinkMarks = env->addWindow(irr::core::rect<irr::s32>(700, 30, 820, 150), false, L"");
	wLinkMarks->getCloseButton()->setVisible(false);
	wLinkMarks->setDrawTitlebar(false);
	wLinkMarks->setDraggable(false);
	wLinkMarks->setVisible(false);
	btnMarksOK = env->addButton(irr::core::recti(45, 45, 75, 75), wLinkMarks, BUTTON_MARKERS_OK, dataManager.GetSysString(1211));
	btnMark[0] = env->addButton(irr::core::recti(10, 10, 40, 40), wLinkMarks, -1, L"\u2196");
	btnMark[1] = env->addButton(irr::core::recti(45, 10, 75, 40), wLinkMarks, -1, L"\u2191");
	btnMark[2] = env->addButton(irr::core::recti(80, 10, 110, 40), wLinkMarks, -1, L"\u2197");
	btnMark[3] = env->addButton(irr::core::recti(10, 45, 40, 75), wLinkMarks, -1, L"\u2190");
	btnMark[4] = env->addButton(irr::core::recti(80, 45, 110, 75), wLinkMarks, -1, L"\u2192");
	btnMark[5] = env->addButton(irr::core::recti(10, 80, 40, 110), wLinkMarks, -1, L"\u2199");
	btnMark[6] = env->addButton(irr::core::recti(45, 80, 75, 110), wLinkMarks, -1, L"\u2193");
	btnMark[7] = env->addButton(irr::core::recti(80, 80, 110, 110), wLinkMarks, -1, L"\u2198");
	for(int i=0;i<8;i++)
		btnMark[i]->setIsPushButton(true);
	//replay window
	wReplay = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1202));
	wReplay->getCloseButton()->setVisible(false);
	wReplay->setVisible(false);
	lstReplayList = env->addListBox(irr::core::rect<irr::s32>(10, 30, 350, 400), wReplay, LISTBOX_REPLAY_LIST, true);
	lstReplayList->setItemHeight(18);
	btnLoadReplay = env->addButton(irr::core::rect<irr::s32>(470, 355, 570, 380), wReplay, BUTTON_LOAD_REPLAY, dataManager.GetSysString(1348));
	btnDeleteReplay = env->addButton(irr::core::rect<irr::s32>(360, 355, 460, 380), wReplay, BUTTON_DELETE_REPLAY, dataManager.GetSysString(1361));
	btnRenameReplay = env->addButton(irr::core::rect<irr::s32>(360, 385, 460, 410), wReplay, BUTTON_RENAME_REPLAY, dataManager.GetSysString(1362));
	btnReplayCancel = env->addButton(irr::core::rect<irr::s32>(470, 385, 570, 410), wReplay, BUTTON_CANCEL_REPLAY, dataManager.GetSysString(1347));
    btnExportVideo=env->addButton({360,325,460,350},wReplay,BUTTON_EXPORT_VIDEO,L"导出视频");
    wVideoExport=env->addWindow({262,160,762,460},false,L"导出录像视频");
    wVideoExport->getCloseButton()->setVisible(false);wVideoExport->setVisible(false);
    auto videoLabel=[&](const wchar_t* label,int y) {env->addStaticText(label,{24,y,170,y+28},false,true,wVideoExport);};
    videoLabel(L"画面方向",44);videoLabel(L"清晰度",88);videoLabel(L"帧率",132);
    cbVideoOrientation=env->addComboBox({180,42,470,74},wVideoExport);cbVideoOrientation->addItem(L"横屏 16:9");cbVideoOrientation->addItem(L"竖屏 9:16");
    cbVideoResolution=env->addComboBox({180,86,470,118},wVideoExport);cbVideoResolution->addItem(L"1080p");cbVideoResolution->addItem(L"720p");
    cbVideoFps=env->addComboBox({180,130,470,162},wVideoExport);cbVideoFps->addItem(L"60 fps");cbVideoFps->addItem(L"30 fps");
    chkVideoEffects=env->addCheckBox(chkEnableSound->isChecked(),{24,182,240,210},wVideoExport,-1,L"游戏音效");
    chkVideoMusic=env->addCheckBox(chkEnableMusic->isChecked(),{270,182,470,210},wVideoExport,-1,L"背景音乐");
    env->addButton({220,246,320,280},wVideoExport,BUTTON_EXPORT_VIDEO_CANCEL,L"取消");
    btnStartVideoExport=env->addButton({330,246,470,280},wVideoExport,BUTTON_EXPORT_VIDEO_START,L"选择位置并导出");
	btnExportDeck = env->addButton(irr::core::rect<irr::s32>(470, 325, 570, 350), wReplay, BUTTON_EXPORT_DECK, dataManager.GetSysString(1369));
	env->addStaticText(dataManager.GetSysString(1349), irr::core::rect<irr::s32>(360, 30, 570, 50), false, true, wReplay);
	stReplayInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 60, 570, 320), false, true, wReplay);
	env->addStaticText(dataManager.GetSysString(1353), irr::core::rect<irr::s32>(360, 275, 570, 295), false, true, wReplay);
	ebRepStartTurn = env->addEditBox(L"", irr::core::rect<irr::s32>(360, 300, 460, 320), true, wReplay, -1);
	ebRepStartTurn->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	//single play window
	wSinglePlay = env->addWindow(irr::core::rect<irr::s32>(220, 100, 800, 520), false, dataManager.GetSysString(1201));
	wSinglePlay->getCloseButton()->setVisible(false);
	wSinglePlay->setVisible(false);
	irr::gui::IGUITabControl* wSingle = env->addTabControl(irr::core::rect<irr::s32>(0, 20, 579, 419), wSinglePlay, true);
	if(gameConf.enable_bot_mode) {
		irr::gui::IGUITab* tabBot = wSingle->addTab(dataManager.GetSysString(1380));
		lstBotList = env->addListBox(irr::core::rect<irr::s32>(10, 10, 350, 350), tabBot, LISTBOX_BOT_LIST, true);
		lstBotList->setItemHeight(18);
		btnStartBot = env->addButton(irr::core::rect<irr::s32>(459, 301, 569, 326), tabBot, BUTTON_BOT_START, dataManager.GetSysString(1211));
		btnBotCancel = env->addButton(irr::core::rect<irr::s32>(459, 331, 569, 356), tabBot, BUTTON_CANCEL_SINGLEPLAY, dataManager.GetSysString(1210));
		env->addStaticText(dataManager.GetSysString(1382), irr::core::rect<irr::s32>(360, 10, 550, 30), false, true, tabBot);
		stBotInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 40, 560, 160), false, true, tabBot);
		cbBotDeckCategory = env->addComboBox(irr::core::rect<irr::s32>(360, 95, 560, 120), tabBot, COMBOBOX_BOT_DECKCATEGORY);
		cbBotDeckCategory->setMaxSelectionRows(6);
		cbBotDeckCategory->setVisible(false);
		cbBotDeck = env->addComboBox(irr::core::rect<irr::s32>(360, 130, 560, 155), tabBot);
		cbBotDeck->setMaxSelectionRows(6);
		cbBotDeck->setVisible(false);
		cbBotRule = env->addComboBox(irr::core::rect<irr::s32>(360, 165, 560, 190), tabBot, COMBOBOX_BOT_RULE);
		cbBotRule->addItem(dataManager.GetSysString(1262));
		cbBotRule->addItem(dataManager.GetSysString(1263));
		cbBotRule->addItem(dataManager.GetSysString(1264));
		cbBotRule->setSelected(gameConf.default_rule - 3);
		chkBotHand = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 200, 560, 220), tabBot, -1, dataManager.GetSysString(1384));
		chkBotNoCheckDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 230, 560, 250), tabBot, -1, dataManager.GetSysString(1229));
		chkBotNoShuffleDeck = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 260, 560, 280), tabBot, -1, dataManager.GetSysString(1230));
	} else { // avoid null pointer
		btnStartBot = env->addButton(irr::core::rect<irr::s32>(0, 0, 0, 0), wSinglePlay);
		btnBotCancel = env->addButton(irr::core::rect<irr::s32>(0, 0, 0, 0), wSinglePlay);
		btnStartBot->setVisible(false);
		btnBotCancel->setVisible(false);
	}
	irr::gui::IGUITab* tabSingle = wSingle->addTab(dataManager.GetSysString(1381));
	lstSinglePlayList = env->addListBox(irr::core::rect<irr::s32>(10, 10, 350, 350), tabSingle, LISTBOX_SINGLEPLAY_LIST, true);
	lstSinglePlayList->setItemHeight(18);
	btnLoadSinglePlay = env->addButton(irr::core::rect<irr::s32>(459, 301, 569, 326), tabSingle, BUTTON_LOAD_SINGLEPLAY, dataManager.GetSysString(1211));
	btnSinglePlayCancel = env->addButton(irr::core::rect<irr::s32>(459, 331, 569, 356), tabSingle, BUTTON_CANCEL_SINGLEPLAY, dataManager.GetSysString(1210));
	env->addStaticText(dataManager.GetSysString(1352), irr::core::rect<irr::s32>(360, 10, 550, 30), false, true, tabSingle);
	stSinglePlayInfo = env->addStaticText(L"", irr::core::rect<irr::s32>(360, 40, 560, 160), false, true, tabSingle);
	chkSinglePlayReturnDeckTop = env->addCheckBox(false, irr::core::rect<irr::s32>(360, 260, 560, 280), tabSingle, -1, dataManager.GetSysString(1238));
	//training setup window
	const auto screen_size = device->getVideoDriver()->getScreenSize();
	int tw = std::min(900, (int)screen_size.Width - 80);
	int th = std::min(300, (int)screen_size.Height - 80);
	if(tw < 700)
		tw = (int)screen_size.Width - 40;
	if(th < 280)
		th = (int)screen_size.Height - 40;
	const int tx = ((int)screen_size.Width - tw) / 2;
	const int ty = ((int)screen_size.Height - th) / 2;
	wTrainingSetup = env->addWindow(irr::core::rect<irr::s32>(tx, ty, tx + tw, ty + th), false, L"训练设置");
	wTrainingSetup->getCloseButton()->setVisible(false);
	wTrainingSetup->setVisible(false);
	env->addStaticText(L"我的卡组", irr::core::rect<irr::s32>(20, 30, 150, 50), false, true, wTrainingSetup, UI_PLAYER_LABEL);
	cbTrainingPlayerDeck = env->addComboBox(irr::core::rect<irr::s32>(160, 25, tw - 160, 50), wTrainingSetup);
	cbTrainingPlayerDeck->setMaxSelectionRows(10);
	btnTrainingEditDeck = env->addButton(irr::core::rect<irr::s32>(tw - 150, 25, tw - 20, 50), wTrainingSetup, BUTTON_TRAINING_EDIT_DECK, L"编辑");
	env->addStaticText(L"对手卡组", irr::core::rect<irr::s32>(20, 65, 150, 85), false, true, wTrainingSetup, UI_OPPONENT_LABEL);
	{
		wchar_t deckdesc[256]{};
		const wchar_t* be_name = dataManager.GetName(89631139);
		myswprintf(deckdesc, L"%ls x40（自动）", be_name && *be_name ? be_name : L"青眼白龙");
		env->addStaticText(deckdesc, irr::core::rect<irr::s32>(160, 65, tw - 20, 85), false, true, wTrainingSetup, UI_OPPONENT_DECK);
	}
	env->addStaticText(L"初始LP", irr::core::rect<irr::s32>(20, 100, 80, 120), false, true, wTrainingSetup, UI_LP_LABEL);
	ebTrainingLP = env->addEditBox(L"8000", irr::core::rect<irr::s32>(85, 95, 200, 120), true, wTrainingSetup);
	env->addStaticText(L"起手张数", irr::core::rect<irr::s32>(230, 100, 310, 120), false, true, wTrainingSetup, UI_HAND_LABEL);
	ebTrainingHand = env->addEditBox(L"5", irr::core::rect<irr::s32>(315, 95, 400, 120), true, wTrainingSetup);
	chkTrainingFixedHand = env->addCheckBox(true, irr::core::rect<irr::s32>(20, 135, 340, 157), wTrainingSetup, -1, L"固定起手（按卡组顺序）");
	btnTrainingPreview = env->addButton(irr::core::rect<irr::s32>(350, 130, 460, 155), wTrainingSetup, BUTTON_TRAINING_PREVIEW, L"预览起手");
	btnTrainingRules = env->addButton(irr::core::rect<irr::s32>(20, 170, 160, 195), wTrainingSetup, BUTTON_TRAINING_RULES, L"行为配置...");
	stTrainingRuleSummary = env->addStaticText(L"行为：未配置（默认合法时发动）",
		irr::core::rect<irr::s32>(170, 170, tw - 20, 195), false, true, wTrainingSetup);
	env->addStaticText(L"在“行为配置”里勾选对手起手卡，并为每张卡设置发动条件。",
		irr::core::rect<irr::s32>(20, 210, tw - 20, 235), false, true, wTrainingSetup, UI_TRAINING_HELP);
	btnTrainingStart = env->addButton(irr::core::rect<irr::s32>(tw - 230, th - 50, tw - 120, th - 25), wTrainingSetup, BUTTON_TRAINING_START, L"开始");
	btnTrainingCancel = env->addButton(irr::core::rect<irr::s32>(tw - 110, th - 50, tw - 20, th - 25), wTrainingSetup, BUTTON_TRAINING_CANCEL, L"返回");
	{
		const int rw = 1000;
		const int rh = 460;
		const int rx = std::max(0, ((int)screen_size.Width - rw) / 2);
		const int ry = std::max(0, ((int)screen_size.Height - rh) / 2);
		wTrainingRules = env->addWindow(irr::core::rect<irr::s32>(rx, ry, rx + rw, ry + rh), false, L"对手行为配置");
		wTrainingRules->getCloseButton()->setVisible(false);
		wTrainingRules->setVisible(false);
		env->addStaticText(L"起手卡", irr::core::rect<irr::s32>(20, 30, 250, 50), false, true, wTrainingRules);
		env->addStaticText(L"行为", irr::core::rect<irr::s32>(260, 30, 470, 50), false, true, wTrainingRules);
		env->addStaticText(L"目标卡", irr::core::rect<irr::s32>(480, 30, 680, 50), false, true, wTrainingRules);
		env->addStaticText(L"搜索", irr::core::rect<irr::s32>(685, 30, 730, 50), false, true, wTrainingRules);
		env->addStaticText(L"效果", irr::core::rect<irr::s32>(740, 30, 800, 50), false, true, wTrainingRules);
		env->addStaticText(L"文本", irr::core::rect<irr::s32>(810, 30, 900, 50), false, true, wTrainingRules);
		for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
			const int y = 60 + i * 34;
			wchar_t label[128]{};
			const wchar_t* card_name = dataManager.GetName(kTrainingHandCards[i]);
			if(i >= 3 && i <= 5)
				myswprintf(label, L"%ls %c", card_name && *card_name ? card_name : L"未知", (wchar_t)(L'A' + (i - 3)));
			else
				myswprintf(label, L"%ls", card_name && *card_name ? card_name : L"未知");
			chkTrainingHand[i] = env->addCheckBox(false, irr::core::rect<irr::s32>(20, y, 250, y + 24),
				wTrainingRules, TRAINING_HAND_CHECKBOX_BASE + i, label);
			cbTrainingRuleBehavior[i] = env->addComboBox(irr::core::rect<irr::s32>(260, y, 470, y + 24), wTrainingRules);
			cbTrainingRuleBehavior[i]->addItem(L"合法时立即发动");
			cbTrainingRuleBehavior[i]->addItem(L"指定怪兽召唤/特殊召唤时");
			cbTrainingRuleBehavior[i]->addItem(L"指定卡效果发动时");
			cbTrainingRuleBehavior[i]->setSelected(0);
			cbTrainingRuleTarget[i] = env->addComboBox(irr::core::rect<irr::s32>(480, y, 680, y + 24), wTrainingRules);
			cbTrainingRuleTarget[i]->setMaxSelectionRows(15);
			env->addButton(irr::core::rect<irr::s32>(685, y, 730, y + 24), wTrainingRules,
				BUTTON_TRAINING_RULES_SEARCH_BASE + i, L"搜索");
			cbTrainingRuleEffect[i] = env->addComboBox(irr::core::rect<irr::s32>(740, y, 800, y + 24), wTrainingRules);
			cbTrainingRuleEffect[i]->addItem(L"#1");
			cbTrainingRuleEffect[i]->addItem(L"#2");
			cbTrainingRuleEffect[i]->addItem(L"#3");
			cbTrainingRuleEffect[i]->setSelected(0);
			env->addButton(irr::core::rect<irr::s32>(810, y, 900, y + 24), wTrainingRules,
				BUTTON_TRAINING_RULES_TEXT_BASE + i, L"效果文本");
		}
		chkTrainingFillHand = env->addCheckBox(true, irr::core::rect<irr::s32>(20, 365, 300, 387),
			wTrainingRules, -1, L"对手起手补满至 5 张");
		env->addStaticText(L"最多勾选 5 张；目标卡可直接选择当前卡组，或用“搜索”从全卡库选择；条件不合法时忽略。",
			irr::core::rect<irr::s32>(310, 363, rw - 20, 390), false, true, wTrainingRules);
		env->addButton(irr::core::rect<irr::s32>(rw - 230, rh - 40, rw - 120, rh - 15), wTrainingRules, BUTTON_TRAINING_RULES_OK, L"确定");
		env->addButton(irr::core::rect<irr::s32>(rw - 110, rh - 40, rw - 20, rh - 15), wTrainingRules, BUTTON_TRAINING_RULES_CANCEL, L"取消");
	}
	{
		const int sw = 620;
		const int sh = 420;
		const int sx = std::max(0, ((int)screen_size.Width - sw) / 2);
		const int sy = std::max(0, ((int)screen_size.Height - sh) / 2);
		wTrainingSearch = env->addWindow(irr::core::rect<irr::s32>(sx, sy, sx + sw, sy + sh), false, L"搜索目标卡");
		wTrainingSearch->getCloseButton()->setVisible(false);
		wTrainingSearch->setVisible(false);
		ebTrainingSearch = env->addEditBox(L"", irr::core::rect<irr::s32>(20, 30, 480, 55), true, wTrainingSearch);
		env->addButton(irr::core::rect<irr::s32>(490, 30, 590, 55), wTrainingSearch, BUTTON_TRAINING_SEARCH_GO, L"搜索");
		lstTrainingSearch = env->addListBox(irr::core::rect<irr::s32>(20, 65, 590, 335), wTrainingSearch, -1, true);
		lstTrainingSearch->setItemHeight(18);
		stTrainingSearchStatus = env->addStaticText(L"", irr::core::rect<irr::s32>(20, 340, 590, 360), false, true, wTrainingSearch);
		env->addButton(irr::core::rect<irr::s32>(sw - 230, sh - 40, sw - 120, sh - 15), wTrainingSearch, BUTTON_TRAINING_SEARCH_OK, L"确定");
		env->addButton(irr::core::rect<irr::s32>(sw - 110, sh - 40, sw - 20, sh - 15), wTrainingSearch, BUTTON_TRAINING_SEARCH_CANCEL, L"取消");
	}
	RefreshTrainingDecks();
	//replay save
	wReplaySave = env->addWindow(irr::core::rect<irr::s32>(510, 200, 820, 320), false, dataManager.GetSysString(1340));
	wReplaySave->getCloseButton()->setVisible(false);
	wReplaySave->setVisible(false);
	env->addStaticText(dataManager.GetSysString(1342), irr::core::rect<irr::s32>(20, 25, 290, 45), false, false, wReplaySave);
	ebRSName =  env->addEditBox(L"", irr::core::rect<irr::s32>(20, 50, 290, 70), true, wReplaySave, -1);
	ebRSName->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	btnRSYes = env->addButton(irr::core::rect<irr::s32>(70, 80, 140, 105), wReplaySave, BUTTON_REPLAY_SAVE, dataManager.GetSysString(1341));
	btnRSNo = env->addButton(irr::core::rect<irr::s32>(170, 80, 240, 105), wReplaySave, BUTTON_REPLAY_CANCEL, dataManager.GetSysString(1212));
	//replay control
	wReplayControl = env->addStaticText(L"", irr::core::rect<irr::s32>(205, 143, 295, 273), true, false, 0, -1, true);
	wReplayControl->setVisible(false);
	btnReplayStart = env->addButton(irr::core::rect<irr::s32>(5, 5, 85, 25), wReplayControl, BUTTON_REPLAY_START, dataManager.GetSysString(1343));
	btnReplayPause = env->addButton(irr::core::rect<irr::s32>(5, 5, 85, 25), wReplayControl, BUTTON_REPLAY_PAUSE, dataManager.GetSysString(1344));
	btnReplaySwap = env->addButton(irr::core::rect<irr::s32>(5, 30, 85, 50), wReplayControl, BUTTON_REPLAY_SWAP, dataManager.GetSysString(1346));
	btnReplayStep = env->addButton(irr::core::rect<irr::s32>(5, 55, 85, 75), wReplayControl, BUTTON_REPLAY_STEP, dataManager.GetSysString(1345));
	btnReplayUndo = env->addButton(irr::core::rect<irr::s32>(5, 80, 85, 100), wReplayControl, BUTTON_REPLAY_UNDO, dataManager.GetSysString(1360));
	btnReplayExit = env->addButton(irr::core::rect<irr::s32>(5, 105, 85, 125), wReplayControl, BUTTON_REPLAY_EXIT, dataManager.GetSysString(1347));
	//chat
	wChat = env->addWindow(irr::core::rect<irr::s32>(307, 615, GAME_WINDOW_WIDTH, GAME_WINDOW_HEIGHT), false, L"");
	wChat->getCloseButton()->setVisible(false);
	wChat->setDraggable(false);
	wChat->setDrawTitlebar(false);
	wChat->setVisible(false);
	ebChatInput = env->addEditBox(L"", irr::core::rect<irr::s32>(3, 2, 711, 22), true, wChat, EDITBOX_CHAT);
	//swap
	btnSpectatorSwap = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_REPLAY_SWAP, dataManager.GetSysString(1346));
	btnSpectatorSwap->setVisible(false);
	//chain buttons
	btnChainIgnore = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_CHAIN_IGNORE, dataManager.GetSysString(1292));
	btnChainAlways = env->addButton(irr::core::rect<irr::s32>(205, 140, 295, 175), 0, BUTTON_CHAIN_ALWAYS, dataManager.GetSysString(1293));
	btnChainWhenAvail = env->addButton(irr::core::rect<irr::s32>(205, 180, 295, 215), 0, BUTTON_CHAIN_WHENAVAIL, dataManager.GetSysString(1294));
	btnChainIgnore->setIsPushButton(true);
	btnChainAlways->setIsPushButton(true);
	btnChainWhenAvail->setIsPushButton(true);
	btnChainIgnore->setVisible(false);
	btnChainAlways->setVisible(false);
	btnChainWhenAvail->setVisible(false);
	//shuffle
	btnShuffle = env->addButton(irr::core::rect<irr::s32>(210, 220, 290, 242), 0, BUTTON_CMD_SHUFFLE, dataManager.GetSysString(1297));
	btnShuffle->setVisible(false);
	//cancel or finish
	btnCancelOrFinish = env->addButton(irr::core::rect<irr::s32>(210, 220, 290, 242), 0, BUTTON_CANCEL_OR_FINISH, dataManager.GetSysString(1295));
	btnCancelOrFinish->setVisible(false);
	//big picture
	wBigCard = env->addWindow(irr::core::rect<irr::s32>(0, 0, 0, 0), false, L"");
	wBigCard->getCloseButton()->setVisible(false);
	wBigCard->setDrawTitlebar(false);
	wBigCard->setDrawBackground(false);
	wBigCard->setVisible(false);
	imgBigCard = env->addImage(irr::core::rect<irr::s32>(0, 0, 0, 0), wBigCard);
	imgBigCard->setScaleImage(false);
	imgBigCard->setUseAlphaChannel(true);
	btnBigCardOriginalSize = env->addButton(irr::core::rect<irr::s32>(205, 100, 295, 135), 0, BUTTON_BIG_CARD_ORIG_SIZE, dataManager.GetSysString(1443));
	btnBigCardZoomIn = env->addButton(irr::core::rect<irr::s32>(205, 140, 295, 175), 0, BUTTON_BIG_CARD_ZOOM_IN, dataManager.GetSysString(1441));
	btnBigCardZoomOut = env->addButton(irr::core::rect<irr::s32>(205, 180, 295, 215), 0, BUTTON_BIG_CARD_ZOOM_OUT, dataManager.GetSysString(1442));
	btnBigCardClose = env->addButton(irr::core::rect<irr::s32>(205, 230, 295, 265), 0, BUTTON_BIG_CARD_CLOSE, dataManager.GetSysString(1440));
	btnBigCardOriginalSize->setVisible(false);
	btnBigCardZoomIn->setVisible(false);
	btnBigCardZoomOut->setVisible(false);
	btnBigCardClose->setVisible(false);
	//leave/surrender/exit
	btnLeaveGame = env->addButton(irr::core::rect<irr::s32>(205, 5, 295, 80), 0, BUTTON_LEAVE_GAME, L"");
	btnTrainingUndo = env->addButton(irr::core::rect<irr::s32>(210, 247, 290, 269), 0, BUTTON_TRAINING_UNDO, L"\u8fd4\u56de\u4e0a\u4e00\u6b65");
	btnTrainingUndo->setEnabled(false);
	btnLeaveGame->setVisible(false);
	btnTrainingUndo->setVisible(false);
	//tip
	stTip = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 150, 150), false, true, 0, -1, true);
	stTip->setBackgroundColor(0xc0ffffff);
	stTip->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stTip->setVisible(false);
	//tip for cards in select / display list
	stCardListTip = env->addStaticText(L"", irr::core::rect<irr::s32>(0, 0, 150, 150), false, true, wCardSelect, TEXT_CARD_LIST_TIP, true);
	stCardListTip->setBackgroundColor(0xc0ffffff);
	stCardListTip->setTextAlignment(irr::gui::EGUIA_CENTER, irr::gui::EGUIA_CENTER);
	stCardListTip->setVisible(false);
	device->setEventReceiver(&menuHandler);
	if(!soundManager.Init()) {
		chkEnableSound->setChecked(false);
		chkEnableSound->setEnabled(false);
		chkEnableSound->setVisible(false);
		chkEnableMusic->setChecked(false);
		chkEnableMusic->setEnabled(false);
		chkEnableMusic->setVisible(false);
		scrSoundVolume->setVisible(false);
		scrMusicVolume->setVisible(false);
		chkMusicMode->setEnabled(false);
		chkMusicMode->setVisible(false);
	}
	SwapYesNoButtons(gameConf.swap_yes_no_button);
	env->getSkin()->setFont(guiFont);
	env->setFocus(wMainMenu);
	for (int i = 0; i < irr::gui::EGDC_COUNT; ++i) {
		auto col = env->getSkin()->getColor((irr::gui::EGUI_DEFAULT_COLOR)i);
		col.setAlpha(224);
		env->getSkin()->setColor((irr::gui::EGUI_DEFAULT_COLOR)i, col);
	}
	appearance = std::make_unique<UiAppearance>(env, driver);
    appearance->BindMenu(wMainMenu, {btnTrainingMode, btnDeckEdit, btnReplayMode, btnResourceSettings, btnModeExit});
    appearance->BindTraining(wTrainingSetup);
    auto bindLabel = [&](int id, const irr::core::recti& rect) { appearance->AddTrainingControl(wTrainingSetup->getElementFromId(id), rect); };
    bindLabel(UI_PLAYER_LABEL, {32,116,136,140});
    bindLabel(UI_OPPONENT_LABEL, {32,164,136,188});
    bindLabel(UI_OPPONENT_DECK, {146,161,668,197});
    bindLabel(UI_LP_LABEL, {32,218,100,240});
    bindLabel(UI_HAND_LABEL, {340,218,420,240});
    bindLabel(UI_TRAINING_HELP, {32,370,668,412});
    appearance->AddTrainingControl(cbTrainingPlayerDeck, {146,110,538,144});
    appearance->AddTrainingControl(btnTrainingEditDeck, {550,110,668,144});
    appearance->AddTrainingControl(ebTrainingLP, {108,210,250,246});
    appearance->AddTrainingControl(ebTrainingHand, {430,210,668,246});
    appearance->AddTrainingControl(chkTrainingFixedHand, {32,268,484,296});
    appearance->AddTrainingControl(btnTrainingPreview, {526,262,668,298});
    appearance->AddTrainingControl(btnTrainingRules, {32,318,182,354});
    appearance->AddTrainingControl(stTrainingRuleSummary, {198,318,668,354});
    appearance->AddTrainingControl(btnTrainingCancel, {430,430,538,466});
    appearance->AddTrainingControl(btnTrainingStart, {550,430,668,466});
    appearance->AddPrimaryButton(btnTrainingStart);
    for(auto* dialog : {wLanWindow,wCreateHost,wHostPrepare,wHand,wFTSelect,wMessage,wSurrender,
        wANCard,wANAttribute,wANRace,wDeckManage,wDMQuery,wReplay,wVideoExport,wSinglePlay,wTrainingRules,wTrainingSearch,wReplaySave})
        appearance->BindDialog(dialog);
    appearance->BindConfirmationDialog(wQuery,stQMessage,btnYes,btnNo);
    appearance->SetConfirmationOrder(gameConf.swap_yes_no_button);
    for(auto* button : {btnLoadReplay,btnSaveDeck,btnStartFilter,btnMsgOK,btnYes,btnSurrenderYes,btnRSYes})
        appearance->AddPrimaryButton(button);
    appearance->CaptureControls();
    appearance->Apply(gameConf.minimal_ui);
    window_size = driver->getScreenSize();
	xScale = window_size.Width / static_cast<float>(GAME_WINDOW_WIDTH);
	yScale = window_size.Height / static_cast<float>(GAME_WINDOW_HEIGHT);
	gMutex.lock();
	OnResize();
	gMutex.unlock();
	return true;
}
void Game::MainLoop() {
	wchar_t cap[256];
	camera = smgr->addCameraSceneNode(0);
	UpdateDuelView();
	smgr->setAmbientLight(irr::video::SColorf(1.0f, 1.0f, 1.0f));
	float atkframe = 0.1f;
	int fps = 0;
	auto lastFpsTime = std::chrono::steady_clock::now();
#ifdef _WIN32
	HANDLE hWaitTimer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_MODIFY_STATE | SYNCHRONIZE);
	bool useHighResTimer = (hWaitTimer != NULL);
	if(!useHighResTimer)
		timeBeginPeriod(1);
#endif
	auto lastFrameTime = std::chrono::steady_clock::now();
	constexpr auto targetFrameDuration = std::chrono::microseconds(16667);
	while(device->run()) {
        bool launched=false;std::wstring exportError;
        if(videoExportLauncher.Poll(launched,exportError)) {
            btnStartVideoExport->setEnabled(true);
            btnStartVideoExport->setText(L"选择位置并导出");
            if(launched) HideElement(wVideoExport);
            else if(!exportError.empty()) {stMessage->setText(exportError.c_str());PopupElement(wMessage);}
        }
		auto size = driver->getScreenSize();
		if(window_size != size) {
			window_size = size;
			xScale = window_size.Width / static_cast<float>(GAME_WINDOW_WIDTH);
			yScale = window_size.Height / static_cast<float>(GAME_WINDOW_HEIGHT);
			gMutex.lock();
			OnResize();
			gMutex.unlock();
		}
		linePattern = (linePattern + 1) % 30;
		stippleMask = (stippleMask << 1) | (stippleMask >> 15);
		atkframe += 0.1f;
		if(atkframe > 6.2832f)
			atkframe -= 6.2832f;
		atkdy = (float)sin(atkframe);
		appearance->SetShellVisible(!dInfo.isStarted && !is_building);
		driver->beginScene(true, true, irr::video::SColor(0, 0, 0, 0));
		gMutex.lock();
        if(replayLayoutActive!=ModernReplay()) {
            replayLayoutActive=ModernReplay();OnResize();dField.RefreshAllCards();
        }
		UpdateReplayCardPreview();
		imageManager.UpdateTextures();
		if(showingcode) imgCard->setImage(imageManager.GetTexture(showingcode,true));
		if(dInfo.isStarted) {
			if(dInfo.isFinished && showcardcode == 1)
				soundManager.PlayBGM(BGM_WIN);
			else if(dInfo.isFinished && (showcardcode == 2 || showcardcode == 3))
				soundManager.PlayBGM(BGM_LOSE);
			else if(dInfo.lp[0] > 0 && dInfo.lp[0] <= dInfo.lp[1] / 2)
				soundManager.PlayBGM(BGM_DISADVANTAGE);
			else if(dInfo.lp[0] > 0 && dInfo.lp[0] >= dInfo.lp[1] * 2)
				soundManager.PlayBGM(BGM_ADVANTAGE);
			else
				soundManager.PlayBGM(BGM_DUEL);
			camera->render();
            if(appearance->Minimal()) appearance->DrawBackground();
            else DrawBackImage(imageManager.tBackGround);
			DrawBackGround();
			DrawActivationPulse();
			DrawCards();
			DrawMisc();
			smgr->drawAll();
			driver->setMaterial(irr::video::IdentityMaterial);
			driver->clearZBuffer();
		} else if(is_building) {
			soundManager.PlayBGM(BGM_DECK);
			if(appearance->Minimal()) appearance->DrawBackground();
            else DrawBackImage(imageManager.tBackGround_deck);
			DrawDeckBd();
		} else {
			soundManager.PlayBGM(BGM_MENU);
			if(appearance->Minimal()) appearance->DrawBackground();
			else DrawBackImage(imageManager.tBackGround_menu);
		}
		DrawGUI();
		DrawSpec();
		gMutex.unlock();
		if(signalFrame > 0) {
			signalFrame--;
			if(!signalFrame)
				frameSignal.Set();
		}
		if(waitFrame >= 0) {
			waitFrame++;
			if(waitFrame % 90 == 0) {
				stHintMsg->setText(dataManager.GetSysString(1390));
			} else if(waitFrame % 90 == 30) {
				stHintMsg->setText(dataManager.GetSysString(1391));
			} else if(waitFrame % 90 == 60) {
				stHintMsg->setText(dataManager.GetSysString(1392));
			}
		}
		driver->endScene();
		if(closeSignal.TryWait())
			CloseDuelWindow();
		fps++;
		auto targetTime = lastFrameTime + targetFrameDuration;
		auto now = std::chrono::steady_clock::now();
		if(now < targetTime) {
#ifdef _WIN32
			if(useHighResTimer)
			{
				auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(targetTime - now);
				if(remaining.count() > 1500) {
					LARGE_INTEGER dueTime;
					dueTime.QuadPart = -(LONGLONG)(remaining.count() - 1000) * 10;
					if(SetWaitableTimer(hWaitTimer, &dueTime, 0, NULL, NULL, FALSE))
						WaitForSingleObject(hWaitTimer, INFINITE);
				}
			}
			else
#endif
			{
				auto sleepTime = targetTime - now - std::chrono::milliseconds(2);
				if(sleepTime > std::chrono::milliseconds(0)) {
					std::this_thread::sleep_for(sleepTime);
				}
			}
			// Spin-wait for sub-millisecond precision.
			// If the window is inactive, sleep 1ms per iteration to avoid wasting CPU.
			while(std::chrono::steady_clock::now() < targetTime) {
				if(device->isWindowActive())
					CPU_PAUSE();
				else
					std::this_thread::sleep_for(std::chrono::milliseconds(1));
			}
		}
		lastFrameTime = targetTime;
		now = std::chrono::steady_clock::now();
		if(now - targetTime > targetFrameDuration)
			lastFrameTime = now;
		if(now - lastFpsTime >= std::chrono::milliseconds(1000)) {
			myswprintf(cap, L"YGO-PRO-Training | FPS: %d", fps);
			device->setWindowCaption(cap);
			fps = 0;
			lastFpsTime += std::chrono::milliseconds(1000);
			if(now - lastFpsTime > std::chrono::milliseconds(1000))
				lastFpsTime = now;
			if(dInfo.time_player == 0 || dInfo.time_player == 1)
				if(dInfo.time_left[dInfo.time_player])
					dInfo.time_left[dInfo.time_player]--;
		}
	}
#ifdef _WIN32
	if(useHighResTimer)
		CloseHandle(hWaitTimer);
	else
		timeEndPeriod(1);
#endif
	videoExportLauncher.Shutdown();
	DuelClient::StopClient(CLIENT_CLOSE_REASON_EXIT);
	if(dInfo.isSingleMode)
		SingleMode::StopPlay(true);
	std::this_thread::sleep_for(std::chrono::milliseconds(500));
	SaveConfig();
	imageManager.ClearTexture();
	appearance.reset();
	device->drop();
}
irr::video::S3DVertex* Game::SpellZone(int player,int sequence,int rule) const {
    return appearance && appearance->Minimal() && sequence==5?matManager.vReplayFieldSpell[player]:matManager.vFieldSzone[player][sequence][rule];
}
void Game::UpdateDuelView() {
    if(!camera) return;
    if(appearance && appearance->Minimal()) {
        DuelView v(window_size,ModernReplay(),dInfo.duel_rule);camera->setProjectionMatrix(v.projection,true);camera->setViewMatrixAffector(v.view);
    } else {
        irr::core::matrix4 projection,view;
        BuildProjectionMatrix(projection,-.90f,.45f,-.42f,.42f,1.f,100.f);
        view.buildCameraLookAtMatrixLH({4.2f,8.f,7.8f},{4.2f,0,0},{0,0,1});
        camera->setProjectionMatrix(projection,false);camera->setViewMatrixAffector(view);
    }
}
void Game::BuildProjectionMatrix(irr::core::matrix4& mProjection, irr::f32 left, irr::f32 right, irr::f32 bottom, irr::f32 top, irr::f32 znear, irr::f32 zfar) {
	for(int i = 0; i < 16; ++i)
		mProjection[i] = 0;
	mProjection[0] = 2.0f * znear / (right - left);
	mProjection[5] = 2.0f * znear / (top - bottom);
	mProjection[8] = (left + right) / (left - right);
	mProjection[9] = (top + bottom) / (bottom - top);
	mProjection[10] = zfar / (zfar - znear);
	mProjection[11] = 1.0f;
	mProjection[14] = znear * zfar / (znear - zfar);
}
void Game::FixFontGlitch() {
	textFont->setTransparency(true);
	guiFont->setTransparency(true);
}
// Wrapper for source files which don't include CGUITTFont.
irr::core::dimension2d<irr::u32> Game::GetGUIFontDimension(const wchar_t* text) const {
	return guiFont->getDimension(text);
}
void Game::InitStaticText(irr::gui::IGUIStaticText* pControl, irr::u32 cWidth, irr::u32 cHeight, irr::gui::CGUITTFont* font, const wchar_t* text) {
	if(pControl == stText && appearance && appearance->Minimal()) font = textFont;
	const auto format_text = SetStaticText(pControl, cWidth, font, text);
	const auto height = font->getDimension(format_text.c_str()).Height;
	if(height <= cHeight) {
		scrCardText->setVisible(false);
		if(env->hasFocus(scrCardText)) env->removeFocus(scrCardText);
		return;
	}
	const irr::u32 lineHeight = std::max(1u, font->getDimension(L"A").Height);
	scrCardText->setVisible(true);
	scrCardText->setMin(0);
	scrCardText->setMax((height - cHeight + lineHeight - 1) / lineHeight);
	scrCardText->setPos(0);
}
std::wstring Game::SetStaticText(irr::gui::IGUIStaticText* pControl, irr::u32 cWidth, irr::gui::CGUITTFont* font, const wchar_t* text, irr::u32 pos) {
	if(pControl == stQMessage && appearance && appearance->Minimal()) {
		pControl->setText(text); // Let the active modern font wrap to the actual confirmation width.
		return text;
	}
	if(pControl == stText) {
		if(appearance && appearance->Minimal()) font = textFont;
		pControl->setOverrideFont(font);
		pControl->setWordWrap(false); // The explicit line breaks below are also used by the scrollbar.
		cWidth = cWidth > 4 ? cWidth - 4 : 1; // Allow for glyph overhang at the right edge.
	}
	int _width = 0;
	irr::u32 _height = 0;
	wchar_t prev = 0;
	std::wstring result;
	result.reserve(4096);
	const size_t text_len = std::wcslen(text);

	for(size_t i = 0; i < text_len ; ++i) {
		wchar_t c = text[i];
		int w = (int)font->getCharDimension(c).Width + font->getKerningWidth(c, prev);
		prev = c;
		if (c == L'\r') {
			continue;
		}
		if (c == L'\n') {
			result.push_back(L'\n');
			_width = 0;
			_height++;
			prev = 0;
			if (_height == pos)
				result.clear();
			continue;
		}
		if (_width > 0 && _width + w > (int)cWidth) {
			result.push_back(L'\n');
			_width = 0;
			_height++;
			prev = 0;
			if (_height == pos)
				result.clear();
		}
		if(!prev) w = (int)font->getCharDimension(c).Width + font->getKerningWidth(c, 0);
		_width += w;
		result.push_back(c);
	}
	if (pControl)
		pControl->setText(result.c_str());
	return result;
}
void Game::LoadExpansions() {
	FileSystem::TraversalDir("./expansions", [](const char* name, bool isdir) {
		if (isdir)
			return;
		char fpath[1024];
		mysnprintf(fpath, "./expansions/%s", name);
		if (IsExtension(name, ".cdb")) {
			if (!dataManager.LoadDB(fpath)) {
				std::string errmsg = "Warning: Failed to load DB file on disk (";
				errmsg.append(fpath);
				errmsg.append(")! ");
				errmsg.append(dataManager.errmsg);
				mainGame->ErrorLog(errmsg.c_str());
			}
			return;
		}
		if (IsExtension(name, ".conf")) {
			dataManager.LoadStrings(fpath);
			return;
		}
		if (IsExtension(name, ".zip") || IsExtension(name, ".ypk")) {
			dataManager.IrrFileSystem->addFileArchive(fpath, false, false, irr::io::EFAT_ZIP);
			return;
		}
	});
	for(irr::u32 i = 0; i < dataManager.IrrFileSystem->getFileArchiveCount(); ++i) {
		auto archive = dataManager.IrrFileSystem->getFileArchive(i)->getFileList();
		auto packStart = deckBuilder.expansionPacks.size();
		for(irr::u32 j = 0; j < archive->getFileCount(); ++j) {
			const char* name = archive->getFullFileName(j).c_str();
			if (IsExtension(name, ".cdb")) {
				if (!dataManager.LoadDB(name)) {
					std::string errmsg = "Warning: Failed to load DB file in expansion archive (";
					errmsg.append(dataManager.IrrFileSystem->getFileArchive(i)->getArchiveName().c_str());
					errmsg.append(" : ");
					errmsg.append(name);
					errmsg.append(")! ");
					errmsg.append(dataManager.errmsg);
					ErrorLog(errmsg.c_str());
				}
				continue;
			}
			if (IsExtension(name, ".conf")) {
				auto reader = dataManager.IrrFileSystem->createAndOpenFile(name);
				dataManager.LoadStrings(reader);
				continue;
			}
			if (!mystrncasecmp(name, "pack/", 5) && IsExtension(name, ".ydk")) {
				wchar_t fname[1024];
				int len = BufferIO::DecodeUTF8(name, fname);
				// TODO: zip file may contain non-UTF8 file name. DecodeUTF8 can't parse it and returns 0.
				if (!len) {
					std::string errmsg = "Warning: Failed to decode deck file name in expansion archive (";
					errmsg.append(dataManager.IrrFileSystem->getFileArchive(i)->getArchiveName().c_str());
					errmsg.append(" : ");
					errmsg.append(name);
					errmsg.append(")! Please make sure the file name is UTF-8 encoded in the archive.");
					ErrorLog(errmsg.c_str());
					continue;
				}
				deckBuilder.expansionPacks.push_back(fname);
				continue;
			}
		}
		std::sort(deckBuilder.expansionPacks.begin() + packStart, deckBuilder.expansionPacks.end());
	}
}
void Game::RefreshCategoryDeck(irr::gui::IGUIComboBox* cbCategory, irr::gui::IGUIComboBox* cbDeck, bool selectlastused) {
	cbCategory->clear();
	cbCategory->addItem(dataManager.GetSysString(1450));
	cbCategory->addItem(dataManager.GetSysString(1451));
	cbCategory->addItem(dataManager.GetSysString(1452));
	cbCategory->addItem(dataManager.GetSysString(1453));
	FileSystem::TraversalDir(L"./deck", [cbCategory](const wchar_t* name, bool isdir) {
		if(isdir) {
			cbCategory->addItem(name);
		}
	});
	cbCategory->setSelected(2);
	if(selectlastused) {
		for(size_t i = 0; i < cbCategory->getItemCount(); ++i) {
			if(!std::wcscmp(cbCategory->getItem(i), gameConf.lastcategory)) {
				cbCategory->setSelected(i);
				break;
			}
		}
	}
	RefreshDeck(cbCategory, cbDeck);
	if(selectlastused) {
		for(size_t i = 0; i < cbDeck->getItemCount(); ++i) {
			if(!std::wcscmp(cbDeck->getItem(i), gameConf.lastdeck)) {
				cbDeck->setSelected(i);
				break;
			}
		}
	}
}
void Game::RefreshDeck(irr::gui::IGUIComboBox* cbCategory, irr::gui::IGUIComboBox* cbDeck) {
	if(cbCategory != cbDBCategory && cbCategory->getSelected() == 0) {
		// can't use pack list in duel
		cbDeck->clear();
		return;
	}
	wchar_t catepath[256];
	DeckManager::GetCategoryPath(catepath, cbCategory->getSelected(), cbCategory->getText());
	cbDeck->clear();
	RefreshDeck(catepath, [cbDeck](const wchar_t* item) { cbDeck->addItem(item); });
}
void Game::RefreshDeck(const wchar_t* deckpath, const std::function<void(const wchar_t*)>& additem) {
	bool isPack = !mywcsncasecmp(deckpath, L"pack", 5); // match 4 chars + 1 null terminator
	if(isPack) {
		for(auto& pack : deckBuilder.expansionPacks) {
			// add pack/xxx.ydk
			additem(pack.substr(5, pack.size() - 9).c_str());
		}
	}
	std::vector<std::wstring> localPacks;
	FileSystem::TraversalDir(deckpath, [additem, isPack, &localPacks](const wchar_t* name, bool isdir) {
		if (!isdir && IsExtension(name, L".ydk")) {
			wchar_t deckname[256]{};
			BufferIO::CopyWideString(name, deckname, std::wcslen(name) - 4);
			if(isPack)
				localPacks.emplace_back(deckname);
			else
				additem(deckname);
		}
	});
	std::sort(localPacks.rbegin(), localPacks.rend());
	for(const auto& pack : localPacks)
		additem(pack.c_str());
}
void Game::RefreshReplay() {
	lstReplayList->clear();
	FileSystem::TraversalDir(L"./replay", [this](const wchar_t* name, bool isdir) {
		if (!isdir && IsExtension(name, L".yrp"))
			lstReplayList->addItem(name);
	});
}
void Game::RefreshSingleplay() {
	lstSinglePlayList->clear();
	stSinglePlayInfo->setText(L"");
	FileSystem::TraversalDir(L"./single", [this](const wchar_t* name, bool isdir) {
		if(!isdir && IsExtension(name, L".lua"))
			lstSinglePlayList->addItem(name);
	});
}
void Game::RefreshTrainingDecks() {
	if(!cbTrainingPlayerDeck)
		return;
	cbTrainingPlayerDeck->clear();
	FileSystem::TraversalDir(L"./deck", [this](const wchar_t* name, bool isdir) {
		if(isdir || !IsExtension(name, L".ydk"))
			return;
		wchar_t base[256]{};
		size_t len = std::wcslen(name);
		if(len <= 4)
			return;
		BufferIO::CopyWideString(name, base, len - 4);
		cbTrainingPlayerDeck->addItem(base);
	});
	if(cbTrainingPlayerDeck->getItemCount() > 0)
		cbTrainingPlayerDeck->setSelected(0);
}
void Game::ShowTrainingSetup() {
	wMainMenu->setVisible(false);
	if(wLanWindow)
		wLanWindow->setVisible(false);
	if(wSinglePlay)
		wSinglePlay->setVisible(false);
	wTrainingSetup->setVisible(true);
	{
		int screen_w = (int)device->getVideoDriver()->getScreenSize().Width;
		int screen_h = (int)device->getVideoDriver()->getScreenSize().Height;
#ifdef _WIN32
		RECT client_rect{};
		if(hWnd && GetClientRect(hWnd, &client_rect)) {
			screen_w = client_rect.right;
			screen_h = client_rect.bottom;
		}
#endif
		const auto r = wTrainingSetup->getRelativePosition();
		const int w = r.getWidth();
		const int h = r.getHeight();
		const int x = std::max(0, (screen_w - w) / 2);
		const int y = std::max(0, (screen_h - h) / 2);
		wTrainingSetup->setRelativePosition(irr::core::rect<irr::s32>(x, y, x + w, y + h));
	}
	RefreshTrainingDecks();
	device->setEventReceiver(&menuHandler);
}
bool Game::BuildOpponentHand(std::vector<uint32_t>& codes, int count) {
	codes.clear();
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		if(chkTrainingHand[i] && chkTrainingHand[i]->isChecked())
			codes.push_back(kTrainingHandCards[i]);
	}
	if((int)codes.size() > count) {
		env->addMessageBox(L"对手起手", L"勾选的起手卡超过起手张数。");
		return false;
	}
	if(!chkTrainingFillHand || chkTrainingFillHand->isChecked()) {
		while((int)codes.size() < count)
			codes.push_back(89631139);
	}
	return true;
}
void Game::OnTrainingHandToggled(int index) {
	if(index < 0 || index >= TRAINING_HAND_CHECKBOX_COUNT)
		return;
	int selected = 0;
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		if(chkTrainingHand[i] && chkTrainingHand[i]->isChecked())
			++selected;
	}
	if(selected > 5) {
		chkTrainingHand[index]->setChecked(false);
		env->addMessageBox(L"对手起手", L"最多只能选择 5 张起手卡。");
	}
}
uint32_t Game::ResolveTrainingTarget(const wchar_t* name) {
	if(!name || !*name)
		return 0;
	uint32_t partial = 0;
	for(const auto& entry : dataManager.GetDataTable()) {
		const wchar_t* card_name = dataManager.GetName(entry.first);
		if(!card_name || !*card_name)
			continue;
		if(!mywcsncasecmp(card_name, name, 256))
			return entry.first;
		if(!partial && std::wcsstr(card_name, name))
			partial = entry.first;
	}
	return partial;
}
void Game::OpenTrainingRules() {
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i)
		training_hand_snapshot[i] = chkTrainingHand[i] && chkTrainingHand[i]->isChecked();
	training_fill_snapshot = chkTrainingFillHand && chkTrainingFillHand->isChecked();
	training_target_codes.clear();
	std::set<uint32_t> seen;
	auto add_target = [&](uint32_t code) {
		if(code != 0 && seen.insert(code).second)
			training_target_codes.push_back(code);
	};
	const int player_index = cbTrainingPlayerDeck ? cbTrainingPlayerDeck->getSelected() : -1;
	if(player_index >= 0) {
		const wchar_t* player_name = cbTrainingPlayerDeck->getItem(player_index);
		if(deckManager.LoadCurrentDeck(player_name, false)) {
			for(auto* card : deckManager.current_deck.main)
				add_target(card->code);
			for(auto* card : deckManager.current_deck.extra)
				add_target(card->code);
		}
	}
	for(const auto& rule : hand_rules)
		add_target(rule.target);
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		cbTrainingRuleTarget[i]->clear();
		for(uint32_t code : training_target_codes) {
			const wchar_t* name = dataManager.GetName(code);
			wchar_t item[128]{};
			myswprintf(item, L"%ls", name && *name ? name : L"未知");
			cbTrainingRuleTarget[i]->addItem(item);
		}
		int selected = -1;
		if(hand_rules[i].target) {
			for(size_t j = 0; j < training_target_codes.size(); ++j) {
				if(training_target_codes[j] == hand_rules[i].target) {
					selected = (int)j;
					break;
				}
			}
		}
		cbTrainingRuleTarget[i]->setSelected(selected);
		cbTrainingRuleBehavior[i]->setSelected(hand_rules[i].behavior);
		cbTrainingRuleEffect[i]->setSelected(hand_rules[i].effect > 0 ? hand_rules[i].effect - 1 : 0);
	}
	wTrainingSetup->setVisible(false);
	wTrainingRules->setVisible(true);
	int screen_w = (int)device->getVideoDriver()->getScreenSize().Width;
	int screen_h = (int)device->getVideoDriver()->getScreenSize().Height;
#ifdef _WIN32
	RECT client_rect{};
	if(hWnd && GetClientRect(hWnd, &client_rect)) {
		screen_w = client_rect.right;
		screen_h = client_rect.bottom;
	}
#endif
	const auto r = wTrainingRules->getRelativePosition();
	const int w = r.getWidth();
	const int h = r.getHeight();
	const int x = std::max(0, (screen_w - w) / 2);
	const int y = std::max(0, (screen_h - h) / 2);
	wTrainingRules->setRelativePosition(irr::core::rect<irr::s32>(x, y, x + w, y + h));
	wTrainingRules->getParent()->bringToFront(wTrainingRules);
}
void Game::CancelTrainingRules() {
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		if(chkTrainingHand[i])
			chkTrainingHand[i]->setChecked(training_hand_snapshot[i]);
	}
	if(chkTrainingFillHand)
		chkTrainingFillHand->setChecked(training_fill_snapshot);
	wTrainingRules->setVisible(false);
	wTrainingSetup->setVisible(true);
}
void Game::ApplyTrainingRules() {
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		const int behavior = cbTrainingRuleBehavior[i]->getSelected();
		const int target_index = cbTrainingRuleTarget[i]->getSelected();
		uint32_t target = 0;
		if(target_index >= 0 && target_index < (int)training_target_codes.size())
			target = training_target_codes[target_index];
		if(behavior != 0 && target == 0) {
			env->addMessageBox(L"行为配置", L"请先从玩家卡组里选择目标卡。");
			return;
		}
		hand_rules[i].behavior = behavior;
		hand_rules[i].target = behavior == 0 ? 0 : target;
		hand_rules[i].effect = behavior == 2 ? cbTrainingRuleEffect[i]->getSelected() + 1 : 0;
	}
	wTrainingRules->setVisible(false);
	wTrainingSetup->setVisible(true);
	std::wstring summary = L"行为：";
	bool any_rule = false;
	int shown = 0;
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT && shown < 3; ++i) {
		if(!chkTrainingHand[i] || !chkTrainingHand[i]->isChecked() || hand_rules[i].behavior == 0)
			continue;
		const wchar_t* card_name = dataManager.GetName(kTrainingHandCards[i]);
		const wchar_t* target_name = dataManager.GetName(hand_rules[i].target);
		if(any_rule)
			summary += L" | ";
		summary += card_name ? card_name : L"?";
		summary += hand_rules[i].behavior == 1 ? L" -> 召唤时" : L" -> 效果时";
		if(target_name) {
			summary += L" -> ";
			summary += target_name;
		}
		if(hand_rules[i].behavior == 2 && hand_rules[i].effect > 0) {
			summary += L" #";
			summary += std::to_wstring(hand_rules[i].effect);
		}
		any_rule = true;
		++shown;
	}
	if(!any_rule)
		summary += L"未配置（默认合法时发动）";
	stTrainingRuleSummary->setText(summary.c_str());
}
void Game::ShowTrainingRuleText(int index) {
	if(index < 0 || index >= TRAINING_HAND_CHECKBOX_COUNT)
		return;
	const int target_index = cbTrainingRuleTarget[index]->getSelected();
	uint32_t code = 0;
	if(target_index >= 0 && target_index < (int)training_target_codes.size())
		code = training_target_codes[target_index];
	if(code == 0) {
		env->addMessageBox(L"卡片效果", L"请先选择目标卡。");
		return;
	}
	const wchar_t* text = dataManager.GetText(code);
	if(!text || !*text) {
		env->addMessageBox(L"卡片效果", L"没有找到这张卡的效果文本。");
		return;
	}
	env->addMessageBox(L"卡片效果", text);
}
void Game::OpenTrainingSearch(int index) {
	if(index < 0 || index >= TRAINING_HAND_CHECKBOX_COUNT)
		return;
	training_search_row = index;
	training_search_codes.clear();
	lstTrainingSearch->clear();
	const int target_index = cbTrainingRuleTarget[index]->getSelected();
	if(target_index >= 0 && target_index < (int)training_target_codes.size()) {
		const wchar_t* name = dataManager.GetName(training_target_codes[target_index]);
		ebTrainingSearch->setText(name ? name : L"");
	} else {
		ebTrainingSearch->setText(L"");
	}
	wTrainingRules->setVisible(false);
	wTrainingSearch->setVisible(true);
	int screen_w = (int)device->getVideoDriver()->getScreenSize().Width;
	int screen_h = (int)device->getVideoDriver()->getScreenSize().Height;
#ifdef _WIN32
	RECT client_rect{};
	if(hWnd && GetClientRect(hWnd, &client_rect)) {
		screen_w = client_rect.right;
		screen_h = client_rect.bottom;
	}
#endif
	const auto r = wTrainingSearch->getRelativePosition();
	const int w = r.getWidth();
	const int h = r.getHeight();
	const int x = std::max(0, (screen_w - w) / 2);
	const int y = std::max(0, (screen_h - h) / 2);
	wTrainingSearch->setRelativePosition(irr::core::rect<irr::s32>(x, y, x + w, y + h));
	wTrainingSearch->getParent()->bringToFront(wTrainingSearch);
}
void Game::RunTrainingSearch() {
	training_search_codes.clear();
	lstTrainingSearch->clear();
	const wchar_t* query = ebTrainingSearch->getText();
	if(!query || !*query)
		return;
	int found = 0;
	for(const auto& entry : dataManager.GetDataTable()) {
		const wchar_t* name = dataManager.GetName(entry.first);
		if(!name || !*name)
			continue;
		if(!DataManager::CardNameContains(name, query))
			continue;
		training_search_codes.push_back(entry.first);
		lstTrainingSearch->addItem(name);
		if(++found >= 200)
			break;
	}
	if(found == 0)
		lstTrainingSearch->addItem(L"未找到相关卡片");
	else
		lstTrainingSearch->setSelected(0);
	{
		wchar_t status[64]{};
		myswprintf(status, L"找到 %d 张卡片", found);
		stTrainingSearchStatus->setText(status);
	}
}
void Game::ApplyTrainingSearch() {
	const int selected = lstTrainingSearch->getSelected();
	if(selected < 0 || selected >= (int)training_search_codes.size())
		return;
	const uint32_t code = training_search_codes[selected];
	auto it = std::find(training_target_codes.begin(), training_target_codes.end(), code);
	int target_index = 0;
	if(it == training_target_codes.end()) {
		training_target_codes.push_back(code);
		target_index = (int)training_target_codes.size() - 1;
		const wchar_t* name = dataManager.GetName(code);
		for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
			wchar_t item[128]{};
			myswprintf(item, L"%ls", name && *name ? name : L"未知");
			cbTrainingRuleTarget[i]->addItem(item);
		}
	} else {
		target_index = (int)(it - training_target_codes.begin());
	}
	if(training_search_row >= 0 && training_search_row < TRAINING_HAND_CHECKBOX_COUNT)
		cbTrainingRuleTarget[training_search_row]->setSelected(target_index);
	wTrainingSearch->setVisible(false);
	wTrainingRules->setVisible(true);
}
void Game::EditTrainingDeck() {
	int player_index = cbTrainingPlayerDeck ? cbTrainingPlayerDeck->getSelected() : -1;
	if(player_index < 0)
		return;
	const wchar_t* player_name = cbTrainingPlayerDeck->getItem(player_index);
	wchar_t path[256]{};
	myswprintf(path, L"./deck/%ls.ydk", player_name);
	open_file = true;
	BufferIO::CopyWideString(path, open_file_name);
	BufferIO::CopyWideString(path, training_deck_path);
	deck_edit_return_training = true;
	wTrainingSetup->setVisible(false);
	ClickButton(btnDeckEdit);
}
bool Game::StartTrainingFromSetup() {
	int player_index = cbTrainingPlayerDeck ? cbTrainingPlayerDeck->getSelected() : -1;
	if(player_index < 0)
		return false;
	const wchar_t* player_name = cbTrainingPlayerDeck->getItem(player_index);
	if(!deckManager.LoadCurrentDeck(player_name, false))
		return false;
	Deck player_deck = deckManager.current_deck;
	TrainingConfig config;
	for(auto* card : player_deck.main)
		config.player_main.push_back(card->code);
	for(auto* card : player_deck.extra)
		config.player_extra.push_back(card->code);
	long lp = ebTrainingLP ? std::wcstol(ebTrainingLP->getText(), nullptr, 10) : 8000;
	long hand = ebTrainingHand ? std::wcstol(ebTrainingHand->getText(), nullptr, 10) : 5;
	if(hand < 0)
		hand = 5;
	if(hand > 20)
		hand = 20;
	config.start_lp = lp > 0 ? (int)lp : 8000;
	config.start_hand = (int)hand;
	config.fixed_hand = chkTrainingFixedHand && chkTrainingFixedHand->isChecked();
	config.draw_count = 1;
	std::vector<uint32_t> opponent_hand;
	if(!BuildOpponentHand(opponent_hand, config.start_hand))
		return false;
	config.opponent_start_hand = (chkTrainingFillHand && chkTrainingFillHand->isChecked())
		? config.start_hand : (int)opponent_hand.size();
	config.opponent_main = opponent_hand;
	while(config.opponent_main.size() < 40)
		config.opponent_main.push_back(89631139);
	config.opponent_extra = BuildTrainingOpponentExtra(dataManager.GetDataTable());
	if(config.opponent_extra.size() != 15) {
		env->addMessageBox(L"训练设置", L"当前卡库中可用的无效果额外怪兽不足，无法组成15张额外卡组。");
		return false;
	}
	config.policy = DUEL_TRAINING_PASSIVE;
	std::map<uint32_t, int> copy_index;
	for(int i = 0; i < TRAINING_HAND_CHECKBOX_COUNT; ++i) {
		if(!chkTrainingHand[i] || !chkTrainingHand[i]->isChecked())
			continue;
		const uint32_t code = kTrainingHandCards[i];
		training_rule rule{};
		rule.card = code;
		rule.copy = (uint8_t)copy_index[code]++;
		rule.behavior = (uint8_t)hand_rules[i].behavior;
		rule.effect = (uint8_t)hand_rules[i].effect;
		if(rule.behavior != TRAINING_BEHAVIOR_LEGAL) {
			if(hand_rules[i].target == 0) {
				env->addMessageBox(L"行为配置", L"请先为这条行为选择目标卡。");
				return false;
			}
			rule.target = hand_rules[i].target;
		}
		config.rules.push_back(rule);
	}
	if(!config.rules.empty())
		config.policy |= DUEL_TRAINING_RULES;
	SingleMode::StartTraining(config);
	return true;
}
void Game::PreviewTrainingHands() {
	int player_index = cbTrainingPlayerDeck ? cbTrainingPlayerDeck->getSelected() : -1;
	if(player_index < 0)
		return;
	const wchar_t* player_name = cbTrainingPlayerDeck->getItem(player_index);
	if(!deckManager.LoadCurrentDeck(player_name, false)) {
		env->addMessageBox(L"起手预览", L"无法读取玩家卡组。");
		return;
	}
	Deck player_deck = deckManager.current_deck;
	long hand = ebTrainingHand ? std::wcstol(ebTrainingHand->getText(), nullptr, 10) : 5;
	if(hand < 0)
		hand = 5;
	if(hand > 20)
		hand = 20;
	std::vector<uint32_t> opponent_hand;
	if(!BuildOpponentHand(opponent_hand, (int)hand))
		return;
	std::wstring text;
	if(!chkTrainingFixedHand || !chkTrainingFixedHand->isChecked())
		text += L"固定起手未开启；这里显示的是卡组顺序预览。\n\n";
	auto append_code = [&](uint32_t code) {
		const wchar_t* name = dataManager.GetName(code);
		if(name && *name)
			text += name;
		else
			text += std::to_wstring(code);
	};
	auto append_player = [&]() {
		text += L"玩家：\n";
		if(player_deck.main.empty()) {
			text += L"  （空）\n";
		} else {
			for(size_t i = 0; i < player_deck.main.size() && (long)i < hand; ++i) {
				text += L"  ";
				append_code(player_deck.main[i]->code);
				text += L"\n";
			}
		}
		text += L"\n";
	};
	auto append_opponent = [&]() {
		text += L"对手：\n";
		if(opponent_hand.empty()) {
			text += L"  （空）\n";
		} else {
			for(uint32_t code : opponent_hand) {
				text += L"  ";
				append_code(code);
				text += L"\n";
			}
		}
		text += L"\n";
	};
	append_player();
	append_opponent();
	env->addMessageBox(L"起手预览", text.c_str());
}
void Game::RefreshBot() {
	if(!gameConf.enable_bot_mode)
		return;
	botInfo.clear();
	FILE* fp = myfopen("bot.conf", "r");
	char linebuf[256]{};
	char strbuf[256]{};
	if(fp) {
		while(std::fgets(linebuf, 256, fp)) {
			if(linebuf[0] == '#')
				continue;
			if(linebuf[0] == '!') {
				BotInfo newinfo;
				if (std::sscanf(linebuf, "!%240[^\n]", strbuf) != 1)
					continue;
				BufferIO::DecodeUTF8(strbuf, newinfo.name);
				if (!std::fgets(linebuf, 256, fp))
					break;
				if (std::sscanf(linebuf, "%240[^\n]", strbuf) != 1)
					continue;
				BufferIO::DecodeUTF8(strbuf, newinfo.command);
				if (!std::fgets(linebuf, 256, fp))
					break;
				if (std::sscanf(linebuf, "%240[^\n]", strbuf) != 1)
					continue;
				BufferIO::DecodeUTF8(strbuf, newinfo.desc);
				if (!std::fgets(linebuf, 256, fp))
					break;
				newinfo.support_master_rule_3 = !!std::strstr(linebuf, "SUPPORT_MASTER_RULE_3");
				newinfo.support_new_master_rule = !!std::strstr(linebuf, "SUPPORT_NEW_MASTER_RULE");
				newinfo.support_master_rule_2020 = !!std::strstr(linebuf, "SUPPORT_MASTER_RULE_2020");
				newinfo.select_deckfile = !!std::strstr(linebuf, "SELECT_DECKFILE");
				int rule = cbBotRule->getSelected() + 3;
				if((rule == 3 && newinfo.support_master_rule_3)
					|| (rule == 4 && newinfo.support_new_master_rule)
					|| (rule == 5 && newinfo.support_master_rule_2020))
					botInfo.push_back(newinfo);
				continue;
			}
		}
		std::fclose(fp);
	}
	lstBotList->clear();
	stBotInfo->setText(L"");
	cbBotDeckCategory->setVisible(false);
	cbBotDeck->setVisible(false);
	for(unsigned int i = 0; i < botInfo.size(); ++i) {
		lstBotList->addItem(botInfo[i].name);
	}
	if(botInfo.size() == 0) {
		SetStaticText(stBotInfo, 200, guiFont, dataManager.GetSysString(1385));
	}
	else {
		RefreshCategoryDeck(cbBotDeckCategory, cbBotDeck);
	}
}
void Game::LoadConfig(const char* file) {
	FILE* fp = myfopen(file, "r");
	if(!fp)
		return;
	char linebuf[CONFIG_LINE_SIZE]{};
	char strbuf[64]{};
	char valbuf[960]{};
	while(std::fgets(linebuf, sizeof linebuf, fp)) {
		if (std::sscanf(linebuf, "%63s = %959s", strbuf, valbuf) != 2)
			continue;
		if(!std::strcmp(strbuf, "ui_theme")) {
            gameConf.minimal_ui = std::strcmp(valbuf, "minimal") == 0;
        } else if(!std::strcmp(strbuf, "antialias")) {
			gameConf.antialias = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "use_d3d")) {
			gameConf.use_d3d = std::strtol(valbuf, nullptr, 10) > 0;
#ifdef _OPENMP
		} else if (!std::strcmp(strbuf, "use_image_scale_multi_thread")) {
			gameConf.use_image_scale_multi_thread = std::strtol(valbuf, nullptr, 10) > 0;
#endif
		} else if (!std::strcmp(strbuf, "use_image_load_background_thread")) {
			gameConf.use_image_load_background_thread = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "errorlog")) {
			gameConf.enable_log = std::strtol(valbuf, nullptr, 10) & 0xff;
		} else if(!std::strcmp(strbuf, "serverport")) {
			gameConf.serverport = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "lasthost")) {
			BufferIO::DecodeUTF8(valbuf, gameConf.lasthost);
		} else if(!std::strcmp(strbuf, "lastport")) {
			BufferIO::DecodeUTF8(valbuf, gameConf.lastport);
		} else if(!std::strcmp(strbuf, "automonsterpos")) {
			gameConf.chkMAutoPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "autospellpos")) {
			gameConf.chkSTAutoPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "randompos")) {
			gameConf.chkRandomPos = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "autochain")) {
			gameConf.chkAutoChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "waitchain")) {
			gameConf.chkWaitChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "showchain")) {
			gameConf.chkDefaultShowChain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "mute_opponent")) {
			gameConf.chkIgnore1 = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "mute_spectators")) {
			gameConf.chkIgnore2 = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "use_lflist")) {
			gameConf.use_lflist = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_lflist")) {
			gameConf.default_lflist = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_rule")) {
			gameConf.default_rule = std::strtol(valbuf, nullptr, 10);
			if(gameConf.default_rule <= 0)
				gameConf.default_rule = DEFAULT_DUEL_RULE;
		} else if(!std::strcmp(strbuf, "hide_setname")) {
			gameConf.hide_setname = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "hide_hint_button")) {
			gameConf.hide_hint_button = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "control_mode")) {
			gameConf.control_mode = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "draw_field_spell")) {
			gameConf.draw_field_spell = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "separate_clear_button")) {
			gameConf.separate_clear_button = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "auto_search_limit")) {
			gameConf.auto_search_limit = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "search_multiple_keywords")) {
			gameConf.search_multiple_keywords = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "ignore_deck_changes")) {
			gameConf.chkIgnoreDeckChanges = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "default_ot")) {
			gameConf.defaultOT = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "enable_bot_mode")) {
			gameConf.enable_bot_mode = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "bot_room_public")) {
			gameConf.bot_room_public = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "quick_animation")) {
			gameConf.quick_animation = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "auto_save_replay")) {
			gameConf.auto_save_replay = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "draw_single_chain")) {
			gameConf.draw_single_chain = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "solid_selection_line")) {
			gameConf.solid_selection_line = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "hide_player_name")) {
			gameConf.hide_player_name = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "prefer_expansion_script")) {
			gameConf.prefer_expansion_script = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "swap_yes_no_button")) {
			gameConf.swap_yes_no_button = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "window_maximized")) {
			gameConf.window_maximized = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "window_width")) {
			gameConf.window_width = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "window_height")) {
			gameConf.window_height = std::strtol(valbuf, nullptr, 10);
		} else if(!std::strcmp(strbuf, "resize_select_window")) {
			gameConf.resize_select_window = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "resize_popup_menu")) {
			int val = std::strtol(valbuf, nullptr, 10);
			gameConf.resize_popup_menu = myclamp(val, 0, 5);
#ifdef YGOPRO_USE_AUDIO
		} else if(!std::strcmp(strbuf, "enable_sound")) {
			gameConf.enable_sound = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "sound_volume")) {
			int vol = std::strtol(valbuf, nullptr, 10);
			gameConf.sound_volume = myclamp(vol, 0, 100);
		} else if(!std::strcmp(strbuf, "enable_music")) {
			gameConf.enable_music = std::strtol(valbuf, nullptr, 10) > 0;
		} else if(!std::strcmp(strbuf, "music_volume")) {
			int vol = std::strtol(valbuf, nullptr, 10);
			gameConf.music_volume = myclamp(vol, 0, 100);
		} else if(!std::strcmp(strbuf, "music_mode")) {
			gameConf.music_mode = std::strtol(valbuf, nullptr, 10);
#endif
		} else {
			// options allowing multiple words
			if (std::sscanf(linebuf, "%63s = %959[^\n]", strbuf, valbuf) != 2)
				continue;
			if (!std::strcmp(strbuf, "textfont")) {
				char* last_space = std::strrchr(valbuf, ' ');
				if (last_space == nullptr)
					continue;
				int fontsize = std::strtol(last_space + 1, nullptr, 10);
				if (fontsize > 0)
					gameConf.textfontsize = fontsize;
				*last_space = 0;
				BufferIO::CopyString(valbuf, gameConf.textfont);
			} else if (!std::strcmp(strbuf, "numfont")) {
				BufferIO::CopyString(valbuf, gameConf.numfont);
			} else if (!std::strcmp(strbuf, "nickname")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.nickname);
			} else if (!std::strcmp(strbuf, "gamename")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.gamename);
			} else if (!std::strcmp(strbuf, "roompass")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.roompass);
			} else if (!std::strcmp(strbuf, "lastcategory")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.lastcategory);
			} else if (!std::strcmp(strbuf, "lastdeck")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.lastdeck);
			} else if(!std::strcmp(strbuf, "bot_deck_path")) {
				BufferIO::DecodeUTF8(valbuf, gameConf.bot_deck_path);
			}
		}
	}
	std::fclose(fp);
}
void Game::SaveConfig() {
	FileSystem::RemoveFile("load-once.conf");
	FILE* fp = myfopen("system.conf", "w");
	std::fprintf(fp, "#config file\n#nickname & gamename should be less than 20 characters\n");
	char linebuf[CONFIG_LINE_SIZE];
	std::fprintf(fp, "use_d3d = %d\n", gameConf.use_d3d ? 1 : 0);
#ifdef _OPENMP
	std::fprintf(fp, "use_image_scale_multi_thread = %d\n", gameConf.use_image_scale_multi_thread ? 1 : 0);
#endif
	std::fprintf(fp, "use_image_load_background_thread = %d\n", gameConf.use_image_load_background_thread ? 1 : 0);
	std::fprintf(fp, "antialias = %d\n", gameConf.antialias);
    std::fprintf(fp, "ui_theme = %s\n", gameConf.minimal_ui ? "minimal" : "classic");
	std::fprintf(fp, "errorlog = %u\n", gameConf.enable_log);
	BufferIO::CopyWideString(ebNickName->getText(), gameConf.nickname);
	BufferIO::EncodeUTF8(gameConf.nickname, linebuf);
	std::fprintf(fp, "nickname = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.gamename, linebuf);
	std::fprintf(fp, "gamename = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.lastcategory, linebuf);
	std::fprintf(fp, "lastcategory = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.lastdeck, linebuf);
	std::fprintf(fp, "lastdeck = %s\n", linebuf);
	std::fprintf(fp, "textfont = %s %d\n", gameConf.textfont, gameConf.textfontsize);
	std::fprintf(fp, "numfont = %s\n", gameConf.numfont);
	std::fprintf(fp, "serverport = %d\n", gameConf.serverport);
	BufferIO::EncodeUTF8(gameConf.lasthost, linebuf);
	std::fprintf(fp, "lasthost = %s\n", linebuf);
	BufferIO::EncodeUTF8(gameConf.lastport, linebuf);
	std::fprintf(fp, "lastport = %s\n", linebuf);
	//settings
	std::fprintf(fp, "automonsterpos = %d\n", (chkMAutoPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "autospellpos = %d\n", (chkSTAutoPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "randompos = %d\n", (chkRandomPos->isChecked() ? 1 : 0));
	std::fprintf(fp, "autochain = %d\n", (chkAutoChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "waitchain = %d\n", (chkWaitChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "showchain = %d\n", (chkDefaultShowChain->isChecked() ? 1 : 0));
	std::fprintf(fp, "mute_opponent = %d\n", (chkIgnore1->isChecked() ? 1 : 0));
	std::fprintf(fp, "mute_spectators = %d\n", (chkIgnore2->isChecked() ? 1 : 0));
	std::fprintf(fp, "use_lflist = %d\n", gameConf.use_lflist);
	std::fprintf(fp, "default_lflist = %d\n", gameConf.default_lflist);
	std::fprintf(fp, "default_rule = %d\n", gameConf.default_rule == DEFAULT_DUEL_RULE ? 0 : gameConf.default_rule);
	std::fprintf(fp, "hide_setname = %d\n", gameConf.hide_setname);
	std::fprintf(fp, "hide_hint_button = %d\n", gameConf.hide_hint_button);
	std::fprintf(fp, "#control_mode = 0: Key A/S/D/R Chain Buttons. control_mode = 1: MouseLeft/MouseRight/NULL/F9 Without Chain Buttons\n");
	std::fprintf(fp, "control_mode = %d\n", gameConf.control_mode);
	std::fprintf(fp, "draw_field_spell = %d\n", gameConf.draw_field_spell);
	std::fprintf(fp, "separate_clear_button = %d\n", gameConf.separate_clear_button);
	std::fprintf(fp, "#auto_search_limit >= 0: Start search automatically when the user enters N chars\n");
	std::fprintf(fp, "auto_search_limit = %d\n", gameConf.auto_search_limit);
	std::fprintf(fp, "#search_multiple_keywords = 0: Disable. 1: Search mutiple keywords with separator \" \". 2: with separator \"+\"\n");
	std::fprintf(fp, "search_multiple_keywords = %d\n", gameConf.search_multiple_keywords);
	std::fprintf(fp, "ignore_deck_changes = %d\n", (chkIgnoreDeckChanges->isChecked() ? 1 : 0));
	std::fprintf(fp, "default_ot = %d\n", gameConf.defaultOT);
	std::fprintf(fp, "enable_bot_mode = %d\n", gameConf.enable_bot_mode);
	BufferIO::EncodeUTF8(gameConf.bot_deck_path, linebuf);
	std::fprintf(fp, "bot_deck_path = %s\n", linebuf);
	std::fprintf(fp, "bot_room_public = %d\n", gameConf.bot_room_public);
	std::fprintf(fp, "quick_animation = %d\n", gameConf.quick_animation);
	std::fprintf(fp, "auto_save_replay = %d\n", (chkAutoSaveReplay->isChecked() ? 1 : 0));
	std::fprintf(fp, "draw_single_chain = %d\n", gameConf.draw_single_chain);
	std::fprintf(fp, "solid_selection_line = %d\n", gameConf.solid_selection_line);
	std::fprintf(fp, "hide_player_name = %d\n", gameConf.hide_player_name);
	std::fprintf(fp, "prefer_expansion_script = %d\n", gameConf.prefer_expansion_script);
	std::fprintf(fp, "swap_yes_no_button = %d\n", (chkSwapYesNoButton->isChecked() ? 1 : 0));
	std::fprintf(fp, "window_maximized = %d\n", (gameConf.window_maximized ? 1 : 0));
	std::fprintf(fp, "window_width = %d\n", gameConf.window_width);
	std::fprintf(fp, "window_height = %d\n", gameConf.window_height);
	std::fprintf(fp, "resize_select_window = %d\n", (chkResizeSelectWindow->isChecked() ? 1 : 0));
	std::fprintf(fp, "resize_popup_menu = %d\n", gameConf.resize_popup_menu);
#ifdef YGOPRO_USE_AUDIO
	std::fprintf(fp, "enable_sound = %d\n", (chkEnableSound->isChecked() ? 1 : 0));
	std::fprintf(fp, "enable_music = %d\n", (chkEnableMusic->isChecked() ? 1 : 0));
	std::fprintf(fp, "#Volume of sound and music, between 0 and 100\n");
	std::fprintf(fp, "sound_volume = %d\n", gameConf.sound_volume);
	std::fprintf(fp, "music_volume = %d\n", gameConf.music_volume);
	std::fprintf(fp, "music_mode = %d\n", (chkMusicMode->isChecked() ? 1 : 0));
#endif
	std::fclose(fp);
}
namespace {
uint64_t ReplayPreviewNow() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
}
void Game::ShowActivatedCardInfo(int code,uint32_t desc,int chain,bool resolving) {
    if(dInfo.isReplay) {
        replayCardPreview.Effect(code,desc,chain,resolving);
        if(replayCardPreview.AutomaticCard(ReplayPreviewNow())) ShowCardInfo(code);
    } else ShowCardInfo(code);
}
void Game::ClearActivatedCardInfo(int chain) {
    if(!dInfo.isReplay) return;
    replayCardPreview.EndEffect(chain);
    if(showingcode && (uint32_t)showingcode==replayCardPreview.EffectCode() && appearance->Minimal()) ShowCardInfo(showingcode);
}
void Game::LayoutReplayEffectText(int scroll) {
    const auto area=stText->getRelativePosition();
    replayEffectPanel->setRelativePosition(area);
    const int width=std::max(1,area.getWidth()-4),height=std::max(1,area.getHeight());
    std::wstring active;
    if(replayCardPreview.Active() && replayCardPreview.EffectCode()==(uint32_t)showingcode) {
        const auto desc=replayCardPreview.Description();
        const wchar_t* raw=desc?dataManager.GetDesc(desc):nullptr;
        std::wstring description=raw && std::wcscmp(raw,dataManager.unknown_string)?raw:L"";
        auto original=(uint32_t)showingcode;
        auto it=dataManager.GetDataTable().find(showingcode);
        if(it!=dataManager.GetDataTable().end()) original=it->second.get_original_code();
        auto effect=FindReplayEffect(showingtext,description,showingcode,original,desc);
        active=effect;
    }
    auto* activeFont=replayEffectFont?replayEffectFont:textFont;
    stReplayEffect->setOverrideFont(activeFont);
    stReplayEffect->setOverrideColor(irr::video::SColor(0xff000000));
    auto activeText=SetStaticText(stReplayEffect,width,activeFont,active.c_str());
    int activeHeight=active.empty()?0:(int)activeFont->getDimension(activeText.c_str()).Height;
    // A video has no interactive scrolling: fit the active effect before considering clipping.
    irr::gui::CGUITTFont* fittedFont=nullptr;
    for(int size=std::max(9,(int)(gameConf.textfontsize*yScale*.8f))-1;
        videoExporting && activeHeight>height && size>=9;--size) {
        auto* next=irr::gui::CGUITTFont::createTTFont(env,gameConf.textfont,size);
        if(!next) break;
        if(fittedFont) fittedFont->drop();
        fittedFont=next;activeFont=next;
        stReplayEffect->setOverrideFont(activeFont);
        activeText=SetStaticText(stReplayEffect,width,activeFont,active.c_str());
        activeHeight=activeFont->getDimension(activeText.c_str()).Height;
    }
    if(fittedFont) fittedFont->drop(); // The static text retains its font reference.
    stReplayBody->setOverrideFont(replayBodyFont?replayBodyFont:textFont);
    stReplayBody->setOverrideColor(irr::video::SColor(0xff96969c));
    const bool showBody=!videoExporting;
    auto bodyText=SetStaticText(stReplayBody,width,replayBodyFont?replayBodyFont:textFont,showBody?showingtext:L"");
    int bodyHeight=showBody?(int)(replayBodyFont?replayBodyFont:textFont)->getDimension(bodyText.c_str()).Height:0;
    int gap=activeHeight && bodyHeight?std::max(8,(int)(8*yScale)):0;
    const int total=activeHeight+gap+bodyHeight;
    const int maximum=std::max(0,total-height);
    scroll=videoExporting?0:std::max(0,std::min(scroll,maximum));
    stReplayEffect->setRelativePosition({0,-scroll,width,activeHeight-scroll});
    stReplayEffect->setVisible(activeHeight>0);
    stReplayBody->setRelativePosition({0,activeHeight+gap-scroll,width,total-scroll});
    stReplayBody->setVisible(showBody);
    scrCardText->setMin(0);scrCardText->setMax(maximum);scrCardText->setPos(scroll);
    scrCardText->setSmallStep(std::max(1,(int)textFont->getDimension(L"A").Height));
    scrCardText->setLargeStep(std::max(1,height*3/4));
    scrCardText->setVisible(!videoExporting && maximum>0);
}
void Game::NotifyReplayPreviewInput(const irr::SEvent& event) {
    if(!dInfo.isReplay || !appearance->Minimal()) return;
    if(event.EventType!=irr::EET_MOUSE_INPUT_EVENT && event.EventType!=irr::EET_KEY_INPUT_EVENT) return;
    std::lock_guard<std::mutex> lock(gMutex);
    auto now=ReplayPreviewNow();
    if(event.EventType==irr::EET_MOUSE_INPUT_EVENT) {
        if(event.MouseInput.Event==irr::EMIE_MOUSE_MOVED)
            replayCardPreview.PointerMoved(event.MouseInput.X,event.MouseInput.Y,now);
        else replayCardPreview.ManualInput(now);
    } else if(event.KeyInput.PressedDown) replayCardPreview.ManualInput(now);
}
void Game::UpdateReplayCardPreview() {
    if(dInfo.isReplay && !dInfo.isReplaySkiping && appearance->Minimal()) {
        auto code=replayCardPreview.AutomaticCard(ReplayPreviewNow());
        if(code) ShowCardInfo(code);
        else if(showingcode && !replayCardPreview.EffectCode() && showingEffectRevision!=replayCardPreview.Revision()) ShowCardInfo(showingcode);
    }
}
void Game::ShowCardInfo(int code, bool resize) {
	if(showingcode == code && !resize && showingEffectRevision==replayCardPreview.Revision())
		return;
    showingEffectRevision=replayCardPreview.Revision();
	wchar_t formatBuffer[256];
	auto& _datas = dataManager.GetDataTable();
	auto cit = _datas.find(code);
	bool is_valid = (cit != _datas.end());
	imgCard->setImage(imageManager.GetTexture(code, true));
	if (is_valid) {
		auto& cd = cit->second;
		myswprintf(formatBuffer, L"%ls[%08d]", dataManager.GetName(cd.get_original_code()), cd.get_original_code());
	}
	else {
		myswprintf(formatBuffer, L"%ls[%08d]", dataManager.GetName(code), code);
	}
	if(dInfo.isReplay) {
        auto nameCode=is_valid?cit->second.get_original_code():(uint32_t)code;
        stName->setText(dataManager.GetName(nameCode));
    } else stName->setText(formatBuffer);
	if(!dInfo.isReplay && !(appearance && appearance->Minimal()) && (int)guiFont->getDimension(formatBuffer).Width > stName->getRelativePosition().getWidth() - gameConf.textfontsize)
		stName->setToolTipText(formatBuffer);
	else
		stName->setToolTipText(nullptr);
    // Keep the type/race/attribute line compact in the narrow replay sidebar.
    stInfo->setOverrideFont(ModernReplay()?replayEffectFont:nullptr);
	int offset = 0;
	if (is_valid && !gameConf.hide_setname) {
		auto& cd = cit->second;
		auto target = cit;
		if (cd.rule_code && _datas.count(cd.rule_code)) {
			target = _datas.find(cd.rule_code);
		}
		if (target->second.setcode[0]) {
			offset = 23;// *yScale;
			const auto& setname = dataManager.FormatSetName(target->second.setcode);
			myswprintf(formatBuffer, L"%ls%ls", dataManager.GetSysString(1329), setname.c_str());
			stSetName->setText(formatBuffer);
		}
		else
			stSetName->setText(L"");
	}
	else {
		stSetName->setText(L"");
	}
	if(is_valid && cit->second.type & TYPE_MONSTER) {
		auto& cd = cit->second;
		const auto& type = dataManager.FormatType(cd.type);
		const auto& race = dataManager.FormatRace(cd.race);
		const auto& attribute = dataManager.FormatAttribute(cd.attribute);
		myswprintf(formatBuffer, L"[%ls] %ls/%ls", type.c_str(), race.c_str(), attribute.c_str());
		stInfo->setText(formatBuffer);
		int offset_info = 0;
		irr::core::dimension2d<unsigned int> dtxt = guiFont->getDimension(formatBuffer);
		if(dtxt.Width > (300 * xScale - 13) - 15)
			offset_info = 15;
		const wchar_t* form = L"\u2605";
		wchar_t adBuffer[64]{};
		wchar_t scaleBuffer[16]{};
		if(!(cd.type & TYPE_LINK)) {
			if(cd.type & TYPE_XYZ)
				form = L"\u2606";
			if(cd.attack < 0 && cd.defense < 0)
				myswprintf(adBuffer, L"?/?");
			else if(cd.attack < 0)
				myswprintf(adBuffer, L"?/%d", cd.defense);
			else if(cd.defense < 0)
				myswprintf(adBuffer, L"%d/?", cd.attack);
			else
				myswprintf(adBuffer, L"%d/%d", cd.attack, cd.defense);
		} else {
			form = L"LINK-";
			const auto& link_marker = dataManager.FormatLinkMarker(cd.link_marker);
			if(cd.attack < 0)
				myswprintf(adBuffer, L"?/-   %ls", link_marker.c_str());
			else
				myswprintf(adBuffer, L"%d/-   %ls", cd.attack, link_marker.c_str());
		}
		if(cd.type & TYPE_PENDULUM) {
			myswprintf(scaleBuffer, L"   %d/%d", cd.lscale, cd.rscale);
		}
		myswprintf(formatBuffer, L"[%ls%d] %ls%ls", form, cd.level, adBuffer, scaleBuffer);
		stDataInfo->setText(formatBuffer);
		int offset_arrows = offset_info;
		dtxt = guiFont->getDimension(formatBuffer);
		if(dtxt.Width > (300 * xScale - 13) - 15)
			offset_arrows += 15;
		stInfo->setRelativePosition(irr::core::rect<irr::s32>(15, 37, 300 * xScale - 13, (60 + offset_info)));
		stDataInfo->setRelativePosition(irr::core::rect<irr::s32>(15, (60 + offset_info), 300 * xScale - 13, (83 + offset_arrows)));
		stSetName->setRelativePosition(irr::core::rect<irr::s32>(15, (83 + offset_arrows), 296 * xScale, (83 + offset_arrows) + offset));
		stText->setRelativePosition(irr::core::rect<irr::s32>(15, (83 + offset_arrows) + offset, 287 * xScale, 324 * yScale));
		scrCardText->setRelativePosition(irr::core::rect<irr::s32>(287 * xScale - 20, (83 + offset_arrows) + offset, 287 * xScale, 324 * yScale));
	}
	else {
		if (is_valid) {
			const auto& type = dataManager.FormatType(cit->second.type);
			myswprintf(formatBuffer, L"[%ls]", type.c_str());
		}
		else
			myswprintf(formatBuffer, L"[%ls]", dataManager.unknown_string);
		stInfo->setText(formatBuffer);
		stDataInfo->setText(L"");
		stSetName->setRelativePosition(irr::core::rect<irr::s32>(15, 60, 296 * xScale, 60 + offset));
		stText->setRelativePosition(irr::core::rect<irr::s32>(15, 60 + offset, 287 * xScale, 324 * yScale));
		scrCardText->setRelativePosition(irr::core::rect<irr::s32>(287 * xScale - 20, 60 + offset, 287 * xScale, 324 * yScale));
	}
    if(ModernReplay() && !ReplayView(window_size).portrait) {
        int width=stText->getParent()->getRelativePosition().getWidth()-6;
        int bottom=stText->getParent()->getRelativePosition().getHeight()-6;
        stName->setRelativePosition({6,4,width,42});
        stInfo->setRelativePosition({6,44,width,84});
        stDataInfo->setRelativePosition({6,84,width,118});
        stSetName->setRelativePosition({6,118,width,118+offset});
        stText->setRelativePosition({6,122+offset,width,bottom});
        scrCardText->setRelativePosition({width-16,122+offset,width,bottom});
    }
    // Keep the scrollbar outside the text and inside the actual tab client area.
    auto textBounds=stText->getRelativePosition();
    const auto client=stText->getParent()->getRelativePosition();
    const int right=std::min(textBounds.LowerRightCorner.X,client.getWidth()-6);
    const int bottom=std::min(textBounds.LowerRightCorner.Y,client.getHeight()-6);
    const int scrollWidth=std::max(12,std::min(24,(int)(16*yScale)));
    const int textRight=std::max(textBounds.UpperLeftCorner.X+1,right-scrollWidth-5);
    textBounds.LowerRightCorner={textRight,std::max(textBounds.UpperLeftCorner.Y+1,bottom)};
    stText->setRelativePosition(textBounds);
    scrCardText->setRelativePosition({textRight+5,textBounds.UpperLeftCorner.Y,right,textBounds.LowerRightCorner.Y});
	showingcode = code;
	showingtext = dataManager.GetText(code);
	const auto& tsize = stText->getRelativePosition();
    const bool replayEffects=ModernReplay() && !ReplayView(window_size).portrait;
    stText->setVisible(!replayEffects);replayEffectPanel->setVisible(replayEffects);
    if(replayEffects) LayoutReplayEffectText();
    else {
        scrCardText->setSmallStep(1);scrCardText->setLargeStep(1);
        InitStaticText(stText, tsize.getWidth(), tsize.getHeight(), guiFont, showingtext);
    }
}
void Game::ClearCardInfo(int player) {
	imgCard->setImage(imageManager.tCover[player]);
	showingcode = 0;
	stName->setText(L"");
	stInfo->setText(L"");
	stDataInfo->setText(L"");
	stSetName->setText(L"");
	stText->setText(L"");
    stReplayEffect->setText(L"");stReplayBody->setText(L"");replayEffectPanel->setVisible(false);
	scrCardText->setVisible(false);
}
void Game::AddLog(const wchar_t* msg, int param) {
	logParam.push_back(param);
	lstLog->addItem(msg);
	if(!env->hasFocus(lstLog)) {
		lstLog->setSelected(-1);
	}
}
void Game::AddChatMsg(const wchar_t* msg, int player, bool play_sound) {
	for(int i = 7; i > 0; --i) {
		chatMsg[i] = chatMsg[i - 1];
		chatTiming[i] = chatTiming[i - 1];
		chatType[i] = chatType[i - 1];
	}
	chatMsg[0].clear();
	chatTiming[0] = 1200;
	chatType[0] = player;
	if(gameConf.hide_player_name && player < 4)
		player = 10;
	if(play_sound)
		soundManager.PlaySoundEffect(SOUND_CHAT);
	switch(player) {
	case 0: //from host
		chatMsg[0].append(dInfo.hostname);
		chatMsg[0].append(L": ");
		break;
	case 1: //from client
		chatMsg[0].append(dInfo.clientname);
		chatMsg[0].append(L": ");
		break;
	case 2: //host tag
		chatMsg[0].append(dInfo.hostname_tag);
		chatMsg[0].append(L": ");
		break;
	case 3: //client tag
		chatMsg[0].append(dInfo.clientname_tag);
		chatMsg[0].append(L": ");
		break;
	case 7: //local name
		chatMsg[0].append(ebNickName->getText());
		chatMsg[0].append(L": ");
		break;
	case 8: //system custom message, no prefix.
		chatMsg[0].append(L"[System]: ");
		break;
	case 9: //error message
		chatMsg[0].append(L"[Script Error]: ");
		break;
	case 10: //hidden name
		chatMsg[0].append(L"[********]: ");
		break;
	default: //from watcher or unknown
		if(player < 11 || player > 19)
			chatMsg[0].append(L"[---]: ");
	}
	chatMsg[0].append(msg);
}
void Game::ClearChatMsg() {
	for(int i = 7; i >= 0; --i) {
		chatTiming[i] = 0;
	}
}
void Game::AddDebugMsg(const char* msg) {
	if (gameConf.enable_log & 0x1) {
		wchar_t wbuf[1024];
		BufferIO::DecodeUTF8(msg, wbuf);
		AddChatMsg(wbuf, 9);
	}
	if (gameConf.enable_log & 0x2) {
		char msgbuf[1040];
		mysnprintf(msgbuf, "[Script Error]: %s", msg);
		ErrorLog(msgbuf);
	}
}
void Game::ErrorLog(const char* msg) {
#ifdef _WIN32
	OutputDebugStringA(msg);
#else
	std::fprintf(stderr, "%s\n", msg);
#endif
	FILE* fp = myfopen("error.log", "a");
	if(!fp)
		return;
	time_t nowtime = std::time(nullptr);
	char timebuf[40];
	std::strftime(timebuf, sizeof timebuf, "%Y-%m-%d %H:%M:%S", std::localtime(&nowtime));
	std::fprintf(fp, "[%s]%s\n", timebuf, msg);
	std::fclose(fp);
}
void Game::ClearTextures() {
	matManager.mCard.setTexture(0, 0);
	ClearCardInfo(0);
	btnPSAU->setImage(nullptr);
	btnPSDU->setImage(nullptr);
	for(int i=0; i<=4; ++i) {
		btnCardSelect[i]->setImage(nullptr);
		btnCardDisplay[i]->setImage(nullptr);
	}
	btnImagePending.clear();
	btnCardImgInfo.clear();
	btnFacedownImgInfo.clear();
	btnFacedownImgInfo[btnPSAD] = {0, false};
	btnFacedownImgInfo[btnPSDD] = {0, true};
	imageManager.ClearTexture();
}
void Game::CloseGameButtons() {
	btnChainIgnore->setVisible(false);
	btnChainAlways->setVisible(false);
	btnChainWhenAvail->setVisible(false);
	btnCancelOrFinish->setVisible(false);
	btnSpectatorSwap->setVisible(false);
	btnShuffle->setVisible(false);
	wSurrender->setVisible(false);
}
void Game::CloseGameWindow() {
	CloseGameButtons();
	for(auto wit = fadingList.begin(); wit != fadingList.end(); ++wit) {
		if(wit->isFadein)
			wit->autoFadeoutFrame = 1;
	}
	wACMessage->setVisible(false);
	wANAttribute->setVisible(false);
	wANCard->setVisible(false);
	wANNumber->setVisible(false);
	wANRace->setVisible(false);
	wCardSelect->setVisible(false);
	wCardDisplay->setVisible(false);
	wCmdMenu->setVisible(false);
	wFTSelect->setVisible(false);
	wHand->setVisible(false);
	wMessage->setVisible(false);
	wOptions->setVisible(false);
	wPhase->setVisible(false);
	wPosSelect->setVisible(false);
	wQuery->setVisible(false);
	wReplayControl->setVisible(false);
	wReplaySave->setVisible(false);
	stHintMsg->setVisible(false);
	stTip->setVisible(false);
}
void Game::CloseDuelWindow() {
    replayCardPreview.Reset();
    activationFrames = 0;
	CloseGameWindow();
	wCardImg->setVisible(false);
	wInfos->setVisible(false);
	wChat->setVisible(false);
	btnSideOK->setVisible(false);
	btnSideShuffle->setVisible(false);
	btnSideSort->setVisible(false);
	btnSideReload->setVisible(false);
	btnLeaveGame->setVisible(false);
	btnTrainingUndo->setVisible(false);
	btnSpectatorSwap->setVisible(false);
	lstLog->clear();
	logParam.clear();
	lstHostList->clear();
	DuelClient::hosts.clear();
	ClearTextures();
	ResizeChatInputWindow();
	closeDoneSignal.Set();
}
int Game::LocalPlayer(int player) const {
	int pid = player ? 1 : 0;
	return dInfo.isFirst ? pid : 1 - pid;
}
int Game::OppositePlayer(int player) {
	auto player_side_bit = dInfo.isTag ? 0x2 : 0x1;
	return player ^ player_side_bit;
}
int Game::ChatLocalPlayer(int player) {
	if(player > 3)
		return player;
	bool is_self;
	if(dInfo.isStarted || is_siding) {
		if(dInfo.isInDuel)
			// when in duel
			player = dInfo.isFirst ? player : OppositePlayer(player);
		else {
			// when changing side or waiting tp result
			auto selftype_boundary = dInfo.isTag ? 2 : 1;
			if(DuelClient::selftype >= selftype_boundary && DuelClient::selftype < 4)
				player = OppositePlayer(player);
		}
		if (DuelClient::selftype >= 4) {
			is_self = false;
		} else if (dInfo.isTag) {
			is_self =  (player & 0x2) == 0 && (player & 0x1) == (DuelClient::selftype & 0x1);
		} else {
			is_self = player == 0;
		}
	} else {
		// when in lobby
		is_self = player == DuelClient::selftype;
	}
	if(dInfo.isTag && (player == 1 || player == 2)) {
		player = 3 - player;
	}
	return player | (is_self ? 0x10 : 0);
}
const wchar_t* Game::LocalName(int local_player) {
	return local_player == 0 ? dInfo.hostname : dInfo.clientname;
}
void Game::SwapYesNoButtons(bool no_first) {
	if(no_first) {
		btnYes->setRelativePosition(irr::core::rect<irr::s32>(295, 216, 395, 248));
		btnNo->setRelativePosition(irr::core::rect<irr::s32>(145, 216, 245, 248));
		btnSurrenderYes->setRelativePosition(irr::core::rect<irr::s32>(200, 105, 250, 130));
		btnSurrenderNo->setRelativePosition(irr::core::rect<irr::s32>(100, 105, 150, 130));
		btnRSYes->setRelativePosition(irr::core::rect<irr::s32>(170, 80, 240, 105));
		btnRSNo->setRelativePosition(irr::core::rect<irr::s32>(70, 80, 140, 105));
		btnDMOK->setRelativePosition(irr::core::rect<irr::s32>(170, 80, 240, 105));
		btnDMCancel->setRelativePosition(irr::core::rect<irr::s32>(70, 80, 140, 105));
	} else {
		btnYes->setRelativePosition(irr::core::rect<irr::s32>(145, 216, 245, 248));
		btnNo->setRelativePosition(irr::core::rect<irr::s32>(295, 216, 395, 248));
		btnSurrenderYes->setRelativePosition(irr::core::rect<irr::s32>(100, 105, 150, 130));
		btnSurrenderNo->setRelativePosition(irr::core::rect<irr::s32>(200, 105, 250, 130));
		btnRSYes->setRelativePosition(irr::core::rect<irr::s32>(70, 80, 140, 105));
		btnRSNo->setRelativePosition(irr::core::rect<irr::s32>(170, 80, 240, 105));
		btnDMOK->setRelativePosition(irr::core::rect<irr::s32>(70, 80, 140, 105));
		btnDMCancel->setRelativePosition(irr::core::rect<irr::s32>(170, 80, 240, 105));
	}
	if(appearance) {
		appearance->SetConfirmationOrder(no_first);
		appearance->LayoutDialog(wQuery,window_size);
	}
}
void Game::OnResize() {
#ifdef _WIN32
	WINDOWPLACEMENT plc;
	plc.length = sizeof(WINDOWPLACEMENT);
	if(GetWindowPlacement(hWnd, &plc))
		gameConf.window_maximized = (plc.showCmd == SW_SHOWMAXIMIZED);
#endif // _WIN32
	if(!gameConf.window_maximized) {
		gameConf.window_width = window_size.Width;
		gameConf.window_height = window_size.Height;
	}

	irr::gui::CGUITTFont* old_numFont = numFont;
	irr::gui::CGUITTFont* old_adFont = adFont;
	irr::gui::CGUITTFont* old_lpcFont = lpcFont;
	irr::gui::CGUITTFont* old_textFont = textFont;
    auto* old_replayBodyFont = replayBodyFont;
    auto* old_replayEffectFont = replayEffectFont;
    float replayFontScale=ModernReplay() && ReplayView(window_size).portrait?
        std::min(window_size.Width/540.f,window_size.Height/960.f):yScale;
	numFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, (replayFontScale > 0.5 ? 16 * replayFontScale : 8));
	adFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, (replayFontScale > 0.75 ? 12 * replayFontScale : 9));
	lpcFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.numfont, 48 * replayFontScale);
	textFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, (replayFontScale > 0.642 ? gameConf.textfontsize * replayFontScale : 9));
    replayEffectFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, std::max(9,(int)(gameConf.textfontsize*replayFontScale*.8f)));
    replayBodyFont = irr::gui::CGUITTFont::createTTFont(env, gameConf.textfont, std::max(9,(int)(gameConf.textfontsize*replayFontScale*.68f)));
    if(old_replayEffectFont) old_replayEffectFont->drop();
    if(old_replayBodyFont) old_replayBodyFont->drop();
	old_numFont->drop();
	old_adFont->drop();
	old_lpcFont->drop();
	old_textFont->drop();

	imageManager.ClearTexture();
	imageManager.ResizeTexture();

	for(auto& it : btnCardImgInfo) {
		auto button = it.first;
		std::pair<int, bool>& imgInfo = it.second;
		btnImagePending[button] = imgInfo;
	}
	for(auto& it : btnFacedownImgInfo) {
		auto button = it.first;
		std::pair<int, bool>& imgInfo = it.second;
		if(imgInfo.second)
			button->setImage(imageManager.tButtonFacedownDefense[imgInfo.first]);
		else
			button->setImage(imageManager.tButtonFacedown[imgInfo.first]);
	}

	wMainMenu->setRelativePosition(ResizeWin(370, 180, 650, 400));
	wDeckEdit->setRelativePosition(Resize(309, 5, 605, 130));
	cbDBDecks->setRelativePosition(Resize(80, 35, 220, 60));
	btnClearDeck->setRelativePosition(Resize(115, 99, 165, 120));
	btnSortDeck->setRelativePosition(Resize(60, 99, 110, 120));
	btnShuffleDeck->setRelativePosition(Resize(5, 99, 55, 120));
	btnSaveDeck->setRelativePosition(Resize(225, 35, 290, 60));
	btnSaveDeckAs->setRelativePosition(Resize(225, 65, 290, 90));
	ebDeckname->setRelativePosition(Resize(80, 65, 220, 90));
	cbDBCategory->setRelativePosition(Resize(80, 5, 220, 30));
	btnManageDeck->setRelativePosition(Resize(225, 5, 290, 30));
	wDeckManage->setRelativePosition(ResizeWin(310, 135, 800, 515));
	scrPackCards->setRelativePosition(Resize(775, 161, 795, 629));

	wSort->setRelativePosition(Resize(930, 132, 1020, 156));
	cbSortType->setRelativePosition(Resize(10, 2, 85, 22));
	wFilter->setRelativePosition(Resize(610, 5, 1020, 130));
	scrFilter->setRelativePosition(Resize(999, 161, 1019, 629));
	cbCardType->setRelativePosition(Resize(60, 25 / 6, 120, 20 + 25 / 6));
	cbCardType2->setRelativePosition(Resize(125, 25 / 6, 195, 20 + 25 / 6));
	cbRace->setRelativePosition(Resize(60, 40 + 75 / 6, 195, 60 + 75 / 6));
	cbAttribute->setRelativePosition(Resize(60, 20 + 50 / 6, 195, 40 + 50 / 6));
	cbLimit->setRelativePosition(Resize(260, 25 / 6, 390, 20 + 25 / 6));
	ebStar->setRelativePosition(Resize(60, 60 + 100 / 6, 95, 80 + 100 / 6));
	ebScale->setRelativePosition(Resize(155, 60 + 100 / 6, 195, 80 + 100 / 6));
	ebAttack->setRelativePosition(Resize(260, 20 + 50 / 6, 340, 40 + 50 / 6));
	ebDefense->setRelativePosition(Resize(260, 40 + 75 / 6, 340, 60 + 75 / 6));
	ebCardName->setRelativePosition(Resize(260, 60 + 100 / 6, 390, 80 + 100 / 6));
	btnEffectFilter->setRelativePosition(Resize(345, 20 + 50 / 6, 390, 60 + 75 / 6));
	btnStartFilter->setRelativePosition(Resize(260, 80 + 125 / 6, 390, 100 + 125 / 6));
	if(btnClearFilter)
		btnClearFilter->setRelativePosition(Resize(205, 80 + 125 / 6, 255, 100 + 125 / 6));
	btnMarksFilter->setRelativePosition(Resize(60, 80 + 125 / 6, 195, 100 + 125 / 6));

	irr::core::recti btncatepos = btnEffectFilter->getAbsolutePosition();
	wCategories->setRelativePosition(irr::core::recti(
		btncatepos.LowerRightCorner.X - wCategories->getRelativePosition().getWidth(),
		btncatepos.LowerRightCorner.Y - btncatepos.getHeight() / 2,
		btncatepos.LowerRightCorner.X,
		btncatepos.LowerRightCorner.Y - btncatepos.getHeight() / 2 + 245));

	wLinkMarks->setRelativePosition(ResizeWin(700, 30, 820, 150));
	stDBCategory->setRelativePosition(Resize(10, 9, 100, 29));
	stDeck->setRelativePosition(Resize(10, 39, 100, 59));
	stCategory->setRelativePosition(Resize(10, 2 + 25 / 6, 70, 22 + 25 / 6));
	stLimit->setRelativePosition(Resize(205, 2 + 25 / 6, 280, 22 + 25 / 6));
	stAttribute->setRelativePosition(Resize(10, 22 + 50 / 6, 70, 42 + 50 / 6));
	stRace->setRelativePosition(Resize(10, 42 + 75 / 6, 70, 62 + 75 / 6));
	stAttack->setRelativePosition(Resize(205, 22 + 50 / 6, 280, 42 + 50 / 6));
	stDefense->setRelativePosition(Resize(205, 42 + 75 / 6, 280, 62 + 75 / 6));
	stStar->setRelativePosition(Resize(10, 62 + 100 / 6, 70, 82 + 100 / 6));
	stSearch->setRelativePosition(Resize(205, 62 + 100 / 6, 280, 82 + 100 / 6));
	stScale->setRelativePosition(Resize(105, 62 + 100 / 6, 165, 82 + 100 / 6));
	btnSideOK->setRelativePosition(Resize(400, 40, 710, 80));
	btnSideShuffle->setRelativePosition(Resize(310, 100, 370, 130));
	btnSideSort->setRelativePosition(Resize(375, 100, 435, 130));
	btnSideReload->setRelativePosition(Resize(440, 100, 500, 130));
	btnDeleteDeck->setRelativePosition(Resize(225, 95, 290, 120));

	wLanWindow->setRelativePosition(ResizeWin(220, 100, 800, 520));
	wCreateHost->setRelativePosition(ResizeWin(320, 100, 700, 520));
	wHostPrepare->setRelativePosition(ResizeWin(270, 120, 750, 440));
	wReplay->setRelativePosition(ResizeWin(220, 100, 800, 520));
	wSinglePlay->setRelativePosition(ResizeWin(220, 100, 800, 520));

	wHand->setRelativePosition(ResizeWin(500, 450, 825, 605));
	wFTSelect->setRelativePosition(ResizeWin(550, 240, 780, 340));
	wMessage->setRelativePosition(ResizeWin(490, 200, 840, 340));
	wACMessage->setRelativePosition(ResizeWin(490, 240, 840, 300));
	wQuery->setRelativePosition(ResizeWin(395, 170, 935, 430));
	wSurrender->setRelativePosition(ResizeWin(490, 200, 840, 340));
	wOptions->setRelativePosition(ResizeWin(395, 170, 935, 430));
	wANNumber->setRelativePosition(ResizeWin(550, 180, 780, 430));
	wANCard->setRelativePosition(ResizeWin(510, 120, 820, 420));
	wANAttribute->setRelativePosition(ResizeWin(500, 200, 830, 285));
	wANRace->setRelativePosition(ResizeWin(480, 200, 850, 410));
	wReplaySave->setRelativePosition(ResizeWin(510, 200, 820, 320));
	wDMQuery->setRelativePosition(ResizeWin(400, 200, 710, 320));
	if(wPosSelect->isVisible())
		ResizePosSelectButtons();
	if(wCardSelect->isVisible())
		ResizeCardSelectButtons(wCardSelect, stCardPos, btnCardSelect, scrCardList, btnSelectOK, dField.selectable_cards);
	if(wCardDisplay->isVisible())
		ResizeCardSelectButtons(wCardDisplay, stDisplayPos, btnCardDisplay, scrDisplayList, btnDisplayOK, dField.display_cards);

	stHintMsg->setRelativePosition(ResizeWin(660 - 160 * xScale, 60, 660 + 160 * xScale, 90));

	//sound / music volume bar
	scrSoundVolume->setRelativePosition(irr::core::recti(scrSoundVolume->getRelativePosition().UpperLeftCorner.X, scrSoundVolume->getRelativePosition().UpperLeftCorner.Y, 20 + (300 * xScale) - 70, scrSoundVolume->getRelativePosition().LowerRightCorner.Y));
	scrMusicVolume->setRelativePosition(irr::core::recti(scrMusicVolume->getRelativePosition().UpperLeftCorner.X, scrMusicVolume->getRelativePosition().UpperLeftCorner.Y, 20 + (300 * xScale) - 70, scrMusicVolume->getRelativePosition().LowerRightCorner.Y));
	scrResizePopupMenu->setRelativePosition(irr::core::recti(scrResizePopupMenu->getRelativePosition().UpperLeftCorner.X, scrResizePopupMenu->getRelativePosition().UpperLeftCorner.Y, 20 + (300 * xScale) - 70, scrResizePopupMenu->getRelativePosition().LowerRightCorner.Y));

	irr::core::recti tabHelperPos = irr::core::recti(0, 0, 300 * xScale - 50, 365 * yScale - 65);
	tabHelper->setRelativePosition(tabHelperPos);
	scrTabHelper->setRelativePosition(irr::core::recti(tabHelperPos.LowerRightCorner.X + 2, 0, tabHelperPos.LowerRightCorner.X + 22, tabHelperPos.LowerRightCorner.Y));
	irr::s32 tabHelperLastY = elmTabHelperLast->getRelativePosition().LowerRightCorner.Y;
	if(tabHelperLastY > tabHelperPos.LowerRightCorner.Y) {
		scrTabHelper->setMax(tabHelperLastY - tabHelperPos.LowerRightCorner.Y + 5);
		scrTabHelper->setPos(0);
		scrTabHelper->setVisible(true);
	}
	else
		scrTabHelper->setVisible(false);

	irr::core::recti tabSystemPos = irr::core::recti(0, 0, 300 * xScale - 50, 365 * yScale - 65);
	tabSystem->setRelativePosition(tabSystemPos);
	scrTabSystem->setRelativePosition(irr::core::recti(tabSystemPos.LowerRightCorner.X + 2, 0, tabSystemPos.LowerRightCorner.X + 22, tabSystemPos.LowerRightCorner.Y));
	irr::s32 tabSystemLastY = elmTabSystemLast->getRelativePosition().LowerRightCorner.Y;
	if(tabSystemLastY > tabSystemPos.LowerRightCorner.Y) {
		scrTabSystem->setMax(tabSystemLastY - tabSystemPos.LowerRightCorner.Y + 5);
		scrTabSystem->setPos(0);
		scrTabSystem->setVisible(true);
	} else
		scrTabSystem->setVisible(false);

	wCardImg->setRelativePosition(ResizeCardImgWin(1, 1, 20, 18));
	imgCard->setRelativePosition(ResizeCardImgWin(10, 9, 0, 0));
	wInfos->setRelativePosition(Resize(1, 275, 301, 639));
	stName->setRelativePosition(irr::core::recti(10, 10, 300 * xScale - 13, 10 + 22));
    stInfo->setRelativePosition({15,37,(int)(300*xScale-13),60});
    stDataInfo->setRelativePosition({15,60,(int)(300*xScale-13),83});
	lstLog->setRelativePosition(Resize(10, 10, 290, 290));
	if(showingcode)
		ShowCardInfo(showingcode, true);
	else
		ClearCardInfo();
	btnClearLog->setRelativePosition(Resize(160, 300, 260, 325));

	wPhase->setRelativePosition(Resize(480, 310, 855, 330));
	btnPhaseStatus->setRelativePosition(Resize(0, 0, 50, 20));
	btnBP->setRelativePosition(Resize(160, 0, 210, 20));
	btnM2->setRelativePosition(Resize(160, 0, 210, 20));
	btnEP->setRelativePosition(Resize(320, 0, 370, 20));

	ResizeChatInputWindow();
	ResizeCmdMenu();

	btnLeaveGame->setRelativePosition(Resize(205, 5, 295, 80));
	btnTrainingUndo->setRelativePosition(Resize(210, 247, 290, 269));
	wReplayControl->setRelativePosition(Resize(205, 143, 295, 273));
	btnReplayStart->setRelativePosition(Resize(5, 5, 85, 25));
	btnReplayPause->setRelativePosition(Resize(5, 5, 85, 25));
	btnReplaySwap->setRelativePosition(Resize(5, 30, 85, 50));
	btnReplayStep->setRelativePosition(Resize(5, 55, 85, 75));
	btnReplayUndo->setRelativePosition(Resize(5, 80, 85, 100));
	btnReplayExit->setRelativePosition(Resize(5, 105, 85, 125));

	btnSpectatorSwap->setRelativePosition(Resize(205, 100, 295, 135));
	btnChainAlways->setRelativePosition(Resize(205, 140, 295, 175));
	btnChainIgnore->setRelativePosition(Resize(205, 100, 295, 135));
	btnChainWhenAvail->setRelativePosition(Resize(205, 180, 295, 215));
	btnShuffle->setRelativePosition(Resize(210, 220, 290, 242));
	btnCancelOrFinish->setRelativePosition(Resize(210, 220, 290, 242));

	btnBigCardOriginalSize->setRelativePosition(Resize(205, 100, 295, 135));
	btnBigCardZoomIn->setRelativePosition(Resize(205, 140, 295, 175));
	btnBigCardZoomOut->setRelativePosition(Resize(205, 180, 295, 215));
	btnBigCardClose->setRelativePosition(Resize(205, 230, 295, 265));

	irr::s32 barWidth = (xScale > 1) ? gameConf.textfontsize * xScale : gameConf.textfontsize;
	env->getSkin()->setSize(irr::gui::EGDS_SCROLLBAR_SIZE, barWidth);
    if(appearance) {
        appearance->Layout(window_size, gameConf.textfont);
        if(appearance->Minimal()) { stTip->setVisible(false);stCardListTip->setVisible(false); }
        if(appearance->Minimal()) {
            wCardImg->setRelativePosition(Resize(1,1,301,275));
            auto cardImage=ResizeCardImgWin(0,9,0,0);
            cardImage+=irr::core::vector2di((int)(300*xScale-cardImage.getWidth())/2,0);
            imgCard->setRelativePosition(cardImage);
            const auto phase=DuelView::PhaseStrip();
            wPhase->setRelativePosition(Resize(phase.UpperLeftCorner.X,phase.UpperLeftCorner.Y,phase.LowerRightCorner.X,phase.LowerRightCorner.Y));
            btnPhaseStatus->setRelativePosition(Resize(0,0,80,28));
            btnBP->setRelativePosition(Resize(0,38,80,66));
            btnM2->setRelativePosition(Resize(0,38,80,66));
            btnEP->setRelativePosition(Resize(0,76,80,104));
            auto action=[&](int index) {auto r=DuelView::ActionButton(index);return Resize(r.UpperLeftCorner.X,r.UpperLeftCorner.Y,r.LowerRightCorner.X,r.LowerRightCorner.Y);};
            btnLeaveGame->setRelativePosition(action(0));
            for(auto* button:{btnChainIgnore,btnSpectatorSwap,btnBigCardOriginalSize}) button->setRelativePosition(action(1));
            for(auto* button:{btnChainAlways,btnBigCardZoomIn}) button->setRelativePosition(action(2));
            for(auto* button:{btnChainWhenAvail,btnBigCardZoomOut}) button->setRelativePosition(action(3));
            for(auto* button:{btnShuffle,btnCancelOrFinish}) button->setRelativePosition(action(4));
            btnTrainingUndo->setRelativePosition(action(5));
            wReplayControl->setRelativePosition(Resize(936,382,1016,584));
            btnReplayStart->setRelativePosition(Resize(5,5,75,32));btnReplayPause->setRelativePosition(Resize(5,5,75,32));
            btnReplaySwap->setRelativePosition(Resize(5,37,75,64));btnReplayStep->setRelativePosition(Resize(5,69,75,96));
            btnReplayUndo->setRelativePosition(Resize(5,101,75,128));btnReplayExit->setRelativePosition(Resize(5,133,75,160));
        }
    }
    if(ModernReplay()) {
        ReplayView layout(window_size);
        wCardImg->setVisible(!layout.portrait);wInfos->setVisible(!layout.portrait);
        wPhase->setVisible(false);
        if(!layout.portrait) {
            wCardImg->setRelativePosition(layout.image);wInfos->setRelativePosition(layout.details);
            int height=std::min(layout.image.getHeight()-8,(int)((layout.image.getWidth()-8)/.7f)),width=(int)(height*.7f);
            int left=(layout.image.getWidth()-width)/2;
            imgCard->setRelativePosition({left,4,left+width,4+height});
            int iw=layout.details.getWidth(),ih=layout.details.getHeight()-32;
            lstLog->setRelativePosition({4,4,iw-8,ih-36});btnClearLog->setRelativePosition({4,ih-32,iw-8,ih-4});
            if(showingcode) ShowCardInfo(showingcode,true);
        }
        wReplayControl->setRelativePosition(layout.controls);
        irr::gui::IGUIButton* buttons[]={btnReplayStart,btnReplaySwap,btnReplayStep,btnReplayUndo,btnReplayExit};
        for(int i=0;i<5;++i) {auto r=layout.Control(i);r-=layout.controls.UpperLeftCorner;buttons[i]->setRelativePosition(r);}
        btnReplayPause->setRelativePosition(btnReplayStart->getRelativePosition());
        dField.RefreshAllCards();
    } else if(dInfo.isStarted) {wCardImg->setVisible(true);wInfos->setVisible(true);wPhase->setVisible(true);}
    UpdateDuelView();
}
void Game::ResizeChatInputWindow() {
	irr::s32 x = wInfos->getRelativePosition().LowerRightCorner.X + 6;
	if(is_building) x = 802 * xScale;
	wChat->setRelativePosition(irr::core::recti(x, window_size.Height - 25, window_size.Width, window_size.Height));
	ebChatInput->setRelativePosition(irr::core::recti(3, 2, window_size.Width - wChat->getRelativePosition().UpperLeftCorner.X - 6, 22));
}
void Game::ResizeCmdMenu() {
	irr::s32 width = GetPopupMenuButtonWidth();
	irr::s32 height = GetPopupMenuButtonHeight();
	wCmdMenu->setRelativePosition(irr::core::recti(0, 0, width, 0));
	btnActivate->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSummon->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSPSummon->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnMSet->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnSSet->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnRepos->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnAttack->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnShowList->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnOperation->setRelativePosition(irr::core::recti(0, 0, width, height));
	btnReset->setRelativePosition(irr::core::recti(0, 0, width, height));
}
void Game::ResizePosSelectButtons() {
	float _xScale = gameConf.resize_select_window ? xScale : 1.0f;
	float _yScale = gameConf.resize_select_window ? yScale : 1.2f;
	irr::s32 imgHeight = CARD_IMG_HEIGHT * 0.5f * _yScale + 0.5f;
	irr::s32 gap = 5 * _xScale + 0.5f;
	irr::s32 btnPosWidth = imgHeight + gap * 2; // Square buttons, width = height
	irr::s32 stride = btnPosWidth + gap;
	int totalWidth = 0, visCount = 0;
	if(btnPSAU->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSAD->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSDU->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	if(btnPSDD->isVisible()) { totalWidth += btnPosWidth; visCount++; }
	totalWidth += (visCount - 1) * gap;
	irr::s32 posY = 19 + 16 * _yScale;
	irr::s32 windowWidth = 30 * _xScale * 2 + stride * 3 - gap;
	irr::s32 windowHeight = posY + 155 * _yScale;
	irr::s32 posX = (windowWidth - totalWidth) / 2;
	if(btnPSAU->isVisible()) {
		btnPSAU->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSAD->isVisible()) {
		btnPSAD->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSDU->isVisible()) {
		btnPSDU->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	if(btnPSDD->isVisible()) {
		btnPSDD->setRelativePosition(irr::core::recti(posX, posY, posX + btnPosWidth, posY + btnPosWidth));
		posX += btnPosWidth + gap;
	}
	wPosSelect->setRelativePosition(irr::core::recti(663 * xScale - windowWidth / 2, 303 * yScale - windowHeight / 2, 663 * xScale + windowWidth / 2, 303 * yScale + windowHeight / 2));
}
void Game::ResizeCardSelectButtons(irr::gui::IGUIWindow* window,
								   irr::gui::IGUIStaticText** labels,
								   irr::gui::IGUIButton** images,
								   irr::gui::IGUIScrollBar* scrollbar,
								   irr::gui::IGUIButton* buttonOK,
								   const std::vector<ClientCard*>& cards) {
	float _xScale = gameConf.resize_select_window ? xScale : 1.0f;
	float _yScale = gameConf.resize_select_window ? yScale : 1.2f;
	irr::s32 gap = 5 * _xScale + 0.5f;
	irr::s32 btnWidth = CARD_IMG_WIDTH * 0.55f * _yScale + 0.5f;
	irr::s32 btnHeight = CARD_IMG_HEIGHT * 0.55f * _yScale + 0.5f;
	irr::s32 stride = btnWidth + gap;
	int startpos = 30 * _xScale;
	int ct = 5;
	if (cards.size() < 5) {
		startpos = 30 * _xScale + stride * (5 - (int)cards.size()) / 2;
		ct = cards.size();
	}
	irr::s32 top = 19 + 11 * _yScale;
	irr::s32 labelHeight = 20 * _yScale;
	irr::s32 minTextHeight = gameConf.textfontsize * 1.4f + 0.5f;
	if (labelHeight < minTextHeight) labelHeight = minTextHeight;
	irr::s32 btnTop = top + labelHeight + gap;
	for (int i = 0; i < ct; ++i) {
		labels[i]->setRelativePosition(irr::core::recti(startpos + stride * i, top, startpos + stride * i + btnWidth, top + labelHeight));
		images[i]->setRelativePosition(irr::core::recti(startpos + stride * i, btnTop, startpos + stride * i + btnWidth, btnTop + btnHeight));
	}
	irr::s32 barTop = btnTop + btnHeight + gap;
	irr::s32 barWidth = stride * ct - gap;
	irr::s32 barHeight = 20 * _yScale;
	if (barHeight > 25) barHeight = 25;
	scrollbar->setRelativePosition(irr::core::recti(startpos, barTop, startpos + barWidth, barTop + barHeight));
	irr::s32 btnOKWidth = 80 * _xScale;
	irr::s32 btnOKHeight = 25 * _yScale;
	if (btnOKHeight < minTextHeight) btnOKHeight = minTextHeight;
	buttonOK->setRelativePosition(irr::core::recti(startpos + barWidth / 2 - btnOKWidth / 2, barTop + barHeight + gap * 2, startpos + barWidth / 2 + btnOKWidth / 2, barTop + barHeight + gap * 2 + btnOKHeight));
	irr::s32 windowWidth = 30 * _xScale * 2 + stride * 5 - gap;
	irr::s32 windowHeight = top + labelHeight + btnHeight + barHeight + btnOKHeight + gap * 6;
	window->setRelativePosition(irr::core::recti(663 * xScale - windowWidth / 2, 263 * yScale - windowHeight / 2, 663 * xScale + windowWidth / 2, 263 * yScale + windowHeight / 2));
}
irr::core::recti Game::Resize(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	x = x * xScale;
	y = y * yScale;
	x2 = x2 * xScale;
	y2 = y2 * yScale;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::recti Game::Resize(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 dx, irr::s32 dy, irr::s32 dx2, irr::s32 dy2) {
	x = x * xScale + dx;
	y = y * yScale + dy;
	x2 = x2 * xScale + dx2;
	y2 = y2 * yScale + dy2;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::vector2di Game::Resize(irr::s32 x, irr::s32 y) {
	x = x * xScale;
	y = y * yScale;
	return irr::core::vector2di(x, y);
}
irr::core::vector2di Game::ResizeReverse(irr::s32 x, irr::s32 y) {
	x = x / xScale;
	y = y / yScale;
	return irr::core::vector2di(x, y);
}
irr::core::recti Game::ResizeWin(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	irr::s32 w = x2 - x;
	irr::s32 h = y2 - y;
	x = (x + w / 2) * xScale - w / 2;
	y = (y + h / 2) * yScale - h / 2;
	x2 = w + x;
	y2 = h + y;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::recti Game::ResizePhaseHint(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 width) {
	x = x * xScale - width / 2;
	y = y * yScale;
	x2 = x2 * xScale;
	y2 = y2 * yScale;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::recti Game::ResizeCardImgWin(irr::s32 x, irr::s32 y, irr::s32 mx, irr::s32 my) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 w = CARD_IMG_WIDTH * mul + mx * xScale;
	irr::s32 h = CARD_IMG_HEIGHT * mul + my * yScale;
	x = x * xScale;
	y = y * yScale;
	return irr::core::recti(x, y, x + w, y + h);
}
irr::core::recti Game::ResizeCardHint(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	return ResizeCardMid(x, y, x2, y2, (x + x2) * 0.5, (y + y2) * 0.5);
}
irr::core::vector2di Game::ResizeCardHint(irr::s32 x, irr::s32 y) {
	return ResizeCardMid(x, y, x + CARD_IMG_WIDTH * 0.5, y + CARD_IMG_HEIGHT * 0.5);
}
irr::core::recti Game::ResizeCardMid(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2, irr::s32 midx, irr::s32 midy) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 cx = midx * xScale;
	irr::s32 cy = midy * yScale;
	x = cx + (x - midx) * mul;
	y = cy + (y - midy) * mul;
	x2 = cx + (x2 - midx) * mul;
	y2 = cy + (y2 - midy) * mul;
	return irr::core::recti(x, y, x2, y2);
}
irr::core::vector2di Game::ResizeCardMid(irr::s32 x, irr::s32 y, irr::s32 midx, irr::s32 midy) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	irr::s32 cx = midx * xScale;
	irr::s32 cy = midy * yScale;
	x = cx + (x - midx) * mul;
	y = cy + (y - midy) * mul;
	return irr::core::vector2di(x, y);
}
irr::core::recti Game::ResizeFit(irr::s32 x, irr::s32 y, irr::s32 x2, irr::s32 y2) {
	float mul = xScale;
	if(xScale > yScale)
		mul = yScale;
	x = x * mul;
	y = y * mul;
	x2 = x2 * mul;
	y2 = y2 * mul;
	return irr::core::recti(x, y, x2, y2);
}

void Game::FixMacOSBundleWorkingDirectory() {
#ifdef __APPLE__
	CFBundleRef main_bundle = CFBundleGetMainBundle();
	if(!main_bundle) {
		return;
	}
	CFURLRef bundle_url = CFBundleCopyBundleURL(main_bundle);
	if(!bundle_url) {
		return;
	}
	CFURLRef bundle_base_url = CFURLCreateCopyDeletingLastPathComponent(nullptr, bundle_url);
	if(!bundle_base_url) {
		CFRelease(bundle_url);
		return;
	}
	CFStringRef bundle_ext = CFURLCopyPathExtension(bundle_url);
	if(bundle_ext) {
		char path[PATH_MAX];
		if(CFStringCompare(bundle_ext, CFSTR("app"), kCFCompareCaseInsensitive) == kCFCompareEqualTo
			&& CFURLGetFileSystemRepresentation(bundle_base_url, true, (UInt8*)path, PATH_MAX)) {
			chdir(path);
		}
		CFRelease(bundle_ext);
	}
	CFRelease(bundle_url);
	CFRelease(bundle_base_url);
#endif //__APPLE__
}
void Game::SetWindowsIcon() {
#ifdef _WIN32
	HINSTANCE hInstance = (HINSTANCE)GetModuleHandleW(nullptr);
	HICON hSmallIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
	HICON hBigIcon = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
	SendMessageW(hWnd, WM_SETICON, ICON_SMALL, (LPARAM)hSmallIcon);
	SendMessageW(hWnd, WM_SETICON, ICON_BIG, (LPARAM)hBigIcon);
#endif
}
void Game::SetWindowsScale(float scale) {
	device->restoreWindow();
	device->setWindowSize(irr::core::dimension2du(GAME_WINDOW_WIDTH * scale, GAME_WINDOW_HEIGHT * scale));
}
void Game::FlashWindow() {
#ifdef _WIN32
	FLASHWINFO fi;
	fi.cbSize = sizeof(FLASHWINFO);
	fi.hwnd = hWnd;
	fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
	fi.uCount = 0;
	fi.dwTimeout = 0;
	FlashWindowEx(&fi);
#endif
}
void Game::SetCursor(irr::gui::ECURSOR_ICON icon) {
	irr::gui::ICursorControl* cursor = device->getCursorControl();
	if(cursor->getActiveIcon() != icon) {
		cursor->setActiveIcon(icon);
	}
}
bool Game::SpawnAsync(const std::wstring& exePath, const std::vector<std::wstring>& args) {
#ifdef _WIN32
	std::wstring cmdLine = L"\"" + exePath + L"\"";
	for (const auto& arg : args) {
		cmdLine += L" \"" + arg + L"\"";
	}

	STARTUPINFOW si;
	PROCESS_INFORMATION pi;
	ZeroMemory(&si, sizeof(si));
	si.cb = sizeof(si);
	ZeroMemory(&pi, sizeof(pi));

	// CreateProcessW can modify the command line buffer, so we need to create a mutable copy of it
	// TODO: Move to C++17 and use cmdLine.data() directly without copying to a vector
	std::vector<wchar_t> cmdBuffer(cmdLine.begin(), cmdLine.end());
	cmdBuffer.push_back(L'\0');

	if (!CreateProcessW(exePath.c_str(), cmdBuffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
		return false;
	}

	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return true;
#else
	std::string exePathUTF8 = BufferIO::EncodeUTF8String(exePath);

	std::vector<std::string> utf8Args;
	utf8Args.emplace_back(exePathUTF8);
	for (const auto& arg : args) {
		utf8Args.push_back(BufferIO::EncodeUTF8String(arg));
	}

	std::vector<char*> execArgs;
	execArgs.reserve(utf8Args.size() + 1);
	for (auto& arg : utf8Args) {
		execArgs.push_back(const_cast<char*>(arg.c_str()));
	}
	execArgs.push_back(nullptr);

	pid_t pid{}; // ignore pid return value, use SIG_IGN to prevent zombie process
	return posix_spawn(&pid, exePathUTF8.c_str(), nullptr, nullptr, execArgs.data(), GetEnviron()) == 0;
#endif
}

}

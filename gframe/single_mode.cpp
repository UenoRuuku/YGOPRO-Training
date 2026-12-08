#include <random>
#include <thread>
#include <cstring>
#include <memory>
#include <mutex>
#include "single_mode.h"
#include "duelclient.h"
#include "game.h"
#include "client_card.h"
#include "data_manager.h"
#include "../ocgcore/mtrandom.h"
#include "../ocgcore/ocgapi.h"

namespace ygo {

intptr_t SingleMode::pduel = 0;
std::atomic<bool> SingleMode::is_closing{false};
std::atomic<bool> SingleMode::is_continuing{false};
std::atomic<bool> SingleMode::is_training{false};
Replay SingleMode::last_replay;
size_t SingleMode::last_replay_response_size = 0;
TrainingConfig SingleMode::training_config;

namespace {
std::unique_ptr<TrainingDuel> training_duel;
std::mutex training_input_mutex;
bool training_waiting = false, training_presenting = false, training_can_undo = false, training_undo_requested = false;
std::vector<uint8_t> training_response;
struct TrainingChainView {
	bool solved = false;
	std::vector<std::array<uint8_t, 4>> targets;
};
TrainingChainView CaptureTrainingChain(const ChainInfo& chain) {
	TrainingChainView view;
	view.solved = chain.solved;
	for(auto* card : chain.target) {
		if(card->overlayTarget) {
			auto* parent = card->overlayTarget;
			view.targets.push_back({parent->controler, static_cast<uint8_t>(parent->location | LOCATION_OVERLAY), parent->sequence, card->sequence});
		} else view.targets.push_back({card->controler, card->location, card->sequence, 0});
	}
	return view;
}
void RestoreTrainingChain(ChainInfo& chain, const TrainingChainView& view) {
	chain.solved = view.solved;
	chain.target.clear();
	for(const auto& location : view.targets)
		if(auto* card = mainGame->dField.GetCard(location[0], location[1], location[2], location[3]))
			chain.target.insert(card);
}
struct TrainingView {
	std::vector<uint8_t> prompt;
	DuelClient::PromptState hints;
	std::vector<TrainingChainView> chains;
	TrainingChainView current_chain;
	int turn = 0;
	std::wstring phase;
	unsigned int disabled_field = 0;
	bool deck_reversed = false, cant_check_grave = false;
	std::map<int, int> player_hints[2];
	size_t log_count = 0;
};
std::vector<TrainingView> training_views;
TrainingView training_prompt;
TrainingView CaptureTrainingView(unsigned char* msg, size_t length) {
	TrainingView view;
	view.prompt.assign(msg, msg + length);
	view.hints = DuelClient::SavePromptState();
	std::lock_guard<std::mutex> lock(mainGame->gMutex);
	view.turn = mainGame->dInfo.turn;
	for(const auto& chain : mainGame->dField.chains) view.chains.push_back(CaptureTrainingChain(chain));
	view.current_chain = CaptureTrainingChain(mainGame->dField.current_chain);
	view.phase = mainGame->btnPhaseStatus->getText();
	view.disabled_field = mainGame->dField.disabled_field;
	view.deck_reversed = mainGame->dField.deck_reversed;
	view.cant_check_grave = mainGame->dField.cant_check_grave;
	for(int p = 0; p < 2; ++p) view.player_hints[p] = mainGame->dField.player_desc_hints[p];
	view.log_count = mainGame->logParam.size();
	return view;
}
void RestoreTrainingView(const TrainingView& view, intptr_t duel) {
	{
		std::lock_guard<std::mutex> lock(mainGame->gMutex);
		// Finish old fade geometry without firing stale response signals.
		for(auto& fade : mainGame->fadingList) {
			fade.guiFading->setRelativePosition(fade.fadingSize);
			fade.guiFading->setVisible(false);
			mainGame->SetImageButtonDrawing(fade.guiFading, false);
		}
		mainGame->fadingList.clear();
		mainGame->CloseGameWindow();
		mainGame->ClearCardInfo();
		mainGame->showcard = 0;
		mainGame->activationFrames = 0;
		mainGame->is_attacking = 0;
		mainGame->dInfo.is_shuffling = false;
		mainGame->dInfo.turn = view.turn;
		mainGame->wPhase->setVisible(true);
		mainGame->btnPhaseStatus->setText(view.phase.c_str());
		mainGame->btnPhaseStatus->setVisible(true);
		mainGame->btnPhaseStatus->setPressed(true);
		mainGame->btnBP->setVisible(false);
		mainGame->btnM2->setVisible(false);
		mainGame->btnEP->setVisible(false);
		while(mainGame->logParam.size() > view.log_count) {
			mainGame->lstLog->removeItem(static_cast<irr::u32>(mainGame->logParam.size() - 1));
			mainGame->logParam.pop_back();
		}
	}
	std::vector<uint8_t> reload(0x10000);
	int length = query_field_info(duel, reload.data());
	DuelClient::ClientAnalyze(reload.data(), length);
	{
		std::lock_guard<std::mutex> lock(mainGame->gMutex);
		SingleMode::SinglePlayReload();
		for(size_t i = 0; i < view.chains.size() && i < mainGame->dField.chains.size(); ++i)
			RestoreTrainingChain(mainGame->dField.chains[i], view.chains[i]);
		RestoreTrainingChain(mainGame->dField.current_chain, view.current_chain);
		mainGame->dField.disabled_field = view.disabled_field;
		mainGame->dField.deck_reversed = view.deck_reversed;
		mainGame->dField.cant_check_grave = view.cant_check_grave;
		for(int p = 0; p < 2; ++p) mainGame->dField.player_desc_hints[p] = view.player_hints[p];
		mainGame->dField.RefreshAllCards();
		if(mainGame->gameConf.control_mode == 0) {
			mainGame->btnChainIgnore->setVisible(true);
			mainGame->btnChainAlways->setVisible(true);
			mainGame->btnChainWhenAvail->setVisible(true);
		}
		mainGame->dField.UpdateChainButtons();
	}
	DuelClient::RestorePromptState(view.hints);
}
}

bool SingleMode::IsTrainingBusy() {
	if(!is_training) return false;
	std::lock_guard<std::mutex> lock(training_input_mutex);
	return !training_waiting || training_presenting;
}
void SingleMode::RequestTrainingUndo() {
	{
		std::lock_guard<std::mutex> lock(training_input_mutex);
		if(!is_training || !training_waiting || training_presenting || !training_can_undo || !training_response.empty()) return;
		training_undo_requested = true;
		training_waiting = false;
	}
	mainGame->singleSignal.Set();
}
bool SingleMode::AnalyzeInput(unsigned char* msg, size_t length) {
	if(!is_training) {
		mainGame->singleSignal.Reset();
		if(!DuelClient::ClientAnalyze(msg, length)) mainGame->singleSignal.Wait();
		return is_continuing;
	}
	bool rewound = false;
	if(msg[0] == MSG_RETRY) {
		if(!training_duel->RejectResponse()) return false;
		DuelClient::RestorePromptState(training_prompt.hints);
	} else training_prompt = CaptureTrainingView(msg, length);
	for(;;) {
		mainGame->singleSignal.Reset(); // Auto-responses during presentation cannot be lost.
		{
			std::lock_guard<std::mutex> lock(training_input_mutex);
			training_waiting = true;
			training_presenting = true;
			training_response.clear();
			training_undo_requested = false;
			training_can_undo = training_duel->UndoTarget() != TrainingDuel::NoCheckpoint;
		}
		const bool automatic = DuelClient::ClientAnalyze(training_prompt.prompt.data(), training_prompt.prompt.size());
		size_t checkpoint = training_duel->MarkDecision(training_prompt.prompt[0], automatic);
		if(checkpoint == training_views.size()) training_views.push_back(training_prompt);
		{
			std::lock_guard<std::mutex> lock(training_input_mutex);
			training_can_undo = training_duel->UndoTarget() != TrainingDuel::NoCheckpoint;
		}
		{
			std::lock_guard<std::mutex> lock(mainGame->gMutex);
			mainGame->btnTrainingUndo->setEnabled(!automatic && training_duel->UndoTarget() != TrainingDuel::NoCheckpoint);
		}
		{
			std::lock_guard<std::mutex> lock(training_input_mutex);
			training_presenting = false;
		}
		bool present_again = false;
		while(is_continuing) {
			std::vector<uint8_t> response;
			bool undo = false;
			{
				std::lock_guard<std::mutex> lock(training_input_mutex);
				response.swap(training_response);
				undo = training_undo_requested;
				training_undo_requested = false;
			}
			if(!response.empty()) {
				training_duel->Respond(response.data(), response.size());
				std::lock_guard<std::mutex> lock(mainGame->gMutex);
				mainGame->btnTrainingUndo->setEnabled(false);
				return !rewound;
			}
			if(undo) {
				{
					std::lock_guard<std::mutex> lock(mainGame->gMutex);
					mainGame->btnTrainingUndo->setEnabled(false);
				}
				size_t target = training_duel->UndoTarget();
				std::string error;
				if(training_duel->Undo(target, []() { return !is_continuing.load(); }, error)) {
					pduel = training_duel->Handle();
					training_prompt = training_views[target];
					training_views.resize(target + 1);
					RestoreTrainingView(training_prompt, pduel);
					rewound = true;
					present_again = true;
					break;
				}
				if(!is_continuing) break;
				mainGame->AddDebugMsg(error.c_str());
				{
					std::lock_guard<std::mutex> lock(mainGame->gMutex);
					mainGame->stHintMsg->setText(L"\u6094\u68cb\u5931\u8d25\uff0c\u5f53\u524d\u5bf9\u5c40\u5df2\u4fdd\u7559\uff0c\u53ef\u7ee7\u7eed\u64cd\u4f5c");
					mainGame->stHintMsg->setVisible(true);
					mainGame->btnTrainingUndo->setEnabled(true);
				}
				std::lock_guard<std::mutex> lock(training_input_mutex);
				training_waiting = true;
			}
			mainGame->singleSignal.Wait();
		}
		if(!present_again) return false;
	}
}

static bool AutoTrainingPlace(uint8_t player, uint8_t count, uint32_t flag, unsigned char* resp) {
	if(count == 0) {
		std::memset(resp, 0, 3);
		return true;
	}
	const uint32_t available = ~flag;
	int written = 0;
	auto add_zone = [&](int p, int location, int seq) {
		if(written >= count)
			return;
		const uint32_t bit = 0x1U << (seq + (p == player ? 0 : 16) + (location == LOCATION_MZONE ? 0 : 8));
		if(!(available & bit))
			return;
		resp[written * 3] = (unsigned char)p;
		resp[written * 3 + 1] = (unsigned char)location;
		resp[written * 3 + 2] = (unsigned char)seq;
		++written;
	};
	for(int side = 0; side < 2; ++side) {
		const int p = side == 0 ? player : 1 - player;
		for(int seq = 0; seq < 7; ++seq) {
			add_zone(p, LOCATION_MZONE, seq);
			if(seq < 5)
				add_zone(p, LOCATION_SZONE, seq);
		}
	}
	return written == count;
}

bool SingleMode::StartPlay() {
	std::thread(SinglePlayThread).detach();
	return true;
}

bool SingleMode::StartTraining(const TrainingConfig& config) {
	bool expected = false;
	if(!is_training.compare_exchange_strong(expected, true)) return false;
	is_closing = false;
	is_continuing = true;
	training_config = config;
	std::thread(TrainingThread).detach();
	return true;
}

void SingleMode::TrainingThread() {
	const TrainingConfig config = training_config;
	const int start_lp = config.start_lp > 0 ? config.start_lp : 8000;

	std::random_device rd;
	std::array<uint32_t, SEED_COUNT> seed{};
	for(auto& value : seed) value = rd();
	set_script_reader(DataManager::ScriptReaderEx);
	set_card_reader(DataManager::CardReader);
	set_message_handler(SingleMode::MessageHandler);
	training_duel.reset(new TrainingDuel(config, seed));
	training_views.clear();
	{
		std::lock_guard<std::mutex> lock(training_input_mutex);
		training_waiting = training_presenting = training_can_undo = training_undo_requested = false;
		training_response.clear();
	}
	mainGame->singleSignal.SetNoWait(false);
	training_duel->Start();
	pduel = training_duel->Handle();

	unsigned char startbuf[32]{};
	auto pbuf = startbuf;
	BufferIO::Write<uint8_t>(pbuf, MSG_START);
	BufferIO::Write<uint8_t>(pbuf, 0);
	BufferIO::Write<uint8_t>(pbuf, CURRENT_RULE);
	BufferIO::Write<int32_t>(pbuf, start_lp);
	BufferIO::Write<int32_t>(pbuf, start_lp);
	BufferIO::Write<uint16_t>(pbuf, query_field_count(pduel, 0, LOCATION_DECK));
	BufferIO::Write<uint16_t>(pbuf, query_field_count(pduel, 0, LOCATION_EXTRA));
	BufferIO::Write<uint16_t>(pbuf, query_field_count(pduel, 1, LOCATION_DECK));
	BufferIO::Write<uint16_t>(pbuf, query_field_count(pduel, 1, LOCATION_EXTRA));

	mainGame->HideElement(mainGame->wTrainingSetup);
	mainGame->ClearCardInfo();
	mainGame->gMutex.lock();
	mainGame->wCardImg->setVisible(true);
	mainGame->wInfos->setVisible(true);
	mainGame->btnLeaveGame->setVisible(true);
	mainGame->btnLeaveGame->setText(dataManager.GetSysString(1210));
	mainGame->btnTrainingUndo->setVisible(true);
	mainGame->btnTrainingUndo->setEnabled(false);
	mainGame->wPhase->setVisible(true);
	mainGame->dField.Clear();
	mainGame->dInfo.isFirst = true;
	mainGame->dInfo.isStarted = true;
	mainGame->dInfo.isFinished = false;
	mainGame->dInfo.isSingleMode = true;
	mainGame->dInfo.turn = 0;
	BufferIO::CopyWideString(mainGame->ebNickName->getText(), mainGame->dInfo.hostname);
	BufferIO::CopyCharArray(L"训练对手", mainGame->dInfo.clientname);
	mainGame->device->setEventReceiver(&mainGame->dField);
	mainGame->gMutex.unlock();

    DuelClient::ClientAnalyze(startbuf, pbuf - startbuf);
    {
        std::lock_guard<std::mutex> lock(mainGame->gMutex);
        // MSG_START only creates anonymous facedown placeholders. The local
        // extra deck must be queried before its first browse, not just after undo.
        SinglePlayRefreshExtra(0);
    }

    while(is_continuing) {
		const auto& frame = training_duel->Step();
		// Copy because undo may truncate history while a prompt waits.
		auto messages = frame.messages;
		const bool ended = (frame.result & PROCESSOR_END) != 0;
		if(!messages.empty()) is_continuing = SinglePlayAnalyze(messages.data(), static_cast<unsigned int>(messages.size()));
		if(ended) is_continuing = false;
	}
	{
		std::lock_guard<std::mutex> lock(training_input_mutex);
		training_waiting = training_presenting = training_can_undo = false;
		training_response.clear();
	}
	mainGame->replaySignal.Reset();
	if(!is_closing) {
		if(last_replay.RecordTraining(*training_duel, mainGame->dInfo.hostname, mainGame->dInfo.clientname)) {
			{
				std::lock_guard<std::mutex> lock(mainGame->gMutex);
				for(auto& fade : mainGame->fadingList) {
					fade.guiFading->setRelativePosition(fade.fadingSize);
					fade.guiFading->setVisible(false);
					mainGame->SetImageButtonDrawing(fade.guiFading, false);
				}
				mainGame->fadingList.clear();
				mainGame->CloseGameWindow();
				mainGame->btnTrainingUndo->setEnabled(false);
				mainGame->btnLeaveGame->setVisible(false);
				time_t now = std::time(nullptr);
				wchar_t name[40]{};
				std::wcsftime(name, 40, L"%Y-%m-%d %H-%M-%S", std::localtime(&now));
				mainGame->ebRSName->setText(name);
				mainGame->actionParam = 0;
				mainGame->wReplaySave->setText(dataManager.GetSysString(1340));
				if(!is_closing) mainGame->PopupElement(mainGame->wReplaySave);
			}
			if(!is_closing) mainGame->replaySignal.Wait();
			if(!is_closing && mainGame->actionParam && !last_replay.SaveReplay(mainGame->ebRSName->getText()))
				mainGame->AddDebugMsg("Failed to save training replay");
		} else mainGame->AddDebugMsg("Failed to record training replay");
	}
	training_duel.reset();
	training_views.clear();
	pduel = 0;
	{
		std::lock_guard<std::mutex> lock(mainGame->gMutex);
		mainGame->btnTrainingUndo->setVisible(false);
	}
	is_training = false;

	if (!is_closing) {
		mainGame->gMutex.lock();
		mainGame->dInfo.isStarted = false;
		mainGame->dInfo.isInDuel = false;
		mainGame->dInfo.isFinished = true;
		mainGame->dInfo.isSingleMode = false;
		mainGame->wCardImg->setVisible(false);
		mainGame->wInfos->setVisible(false);
		mainGame->wPhase->setVisible(false);
		mainGame->btnLeaveGame->setVisible(false);
		mainGame->gMutex.unlock();
		mainGame->closeDoneSignal.Reset();
		mainGame->closeSignal.Set();
		mainGame->closeDoneSignal.Wait();
		mainGame->gMutex.lock();
		mainGame->ShowElement(mainGame->wTrainingSetup);
		mainGame->stTip->setVisible(false);
		mainGame->device->setEventReceiver(&mainGame->menuHandler);
		mainGame->gMutex.unlock();
		if (mainGame->exit_on_return)
			mainGame->device->closeDevice();
	}
}

void SingleMode::StopPlay(bool is_exiting) {
	is_closing = is_exiting;
	is_continuing = false;
	mainGame->actionSignal.Set();
	mainGame->singleSignal.Set();
	if(is_exiting) mainGame->replaySignal.Set();
}
void SingleMode::SetResponse(unsigned char* resp, unsigned int len) {
	if(is_training) {
		std::lock_guard<std::mutex> lock(training_input_mutex);
		if(!training_waiting || training_undo_requested || !len || len > SIZE_RETURN_VALUE || !training_response.empty()) return;
		training_response.assign(resp, resp + len);
		training_waiting = false;
		return;
	}
	if(!pduel) return;
	last_replay_response_size = last_replay.WriteResponse(resp, len);
	set_responseb(pduel, resp);
}
void SingleMode::SinglePlayThread() {
	const int start_lp = 8000;
	const int start_hand = 5;
	const int draw_count = 1;
	mainGame->dInfo.Clear();
	int opt = 0;
	std::random_device rd;
	ExtendedReplayHeader rh;
	rh.base.id = REPLAY_ID_YRP2;
	rh.base.version = PRO_VERSION;
	rh.base.flag = REPLAY_UNIFORM | REPLAY_SINGLE_MODE;
	rh.base.start_time = (uint32_t)std::time(nullptr);
	rh.base.props[7] = static_cast<uint8_t>(ShuffleVersion::None);
	for (auto& x : rh.seed_sequence)
		x = rd();
	std::seed_seq seed(rh.seed_sequence, rh.seed_sequence + SEED_COUNT);
	std::mt19937 rnd(seed);
	uint32_t duel_seed[SEED_COUNT]{};
	for (auto& x : duel_seed)
		x = rnd();
	set_script_reader(DataManager::ScriptReaderEx);
	set_card_reader(DataManager::CardReader);
	set_message_handler(SingleMode::MessageHandler);
	pduel = create_duel_v2(duel_seed);
	set_player_info(pduel, 0, start_lp, start_hand, draw_count);
	set_player_info(pduel, 1, start_lp, start_hand, draw_count);
	mainGame->dInfo.lp[0] = start_lp;
	mainGame->dInfo.lp[1] = start_lp;
	mainGame->dInfo.start_lp = start_lp;
	myswprintf(mainGame->dInfo.strLP[0], L"%d", mainGame->dInfo.lp[0]);
	myswprintf(mainGame->dInfo.strLP[1], L"%d", mainGame->dInfo.lp[1]);
	BufferIO::CopyWideString(mainGame->ebNickName->getText(), mainGame->dInfo.hostname);
	mainGame->dInfo.clientname[0] = 0;
	mainGame->dInfo.player_type = 0;
	mainGame->dInfo.turn = 0;
	if(mainGame->chkSinglePlayReturnDeckTop->isChecked())
		opt |= DUEL_RETURN_DECK_TOP;
	char filename[256]{};
	int slen = 0;
	if(mainGame->open_file) {
		mainGame->open_file = false;
		slen = BufferIO::EncodeUTF8(mainGame->open_file_name, filename);
		if(!preload_script(pduel, filename)) {
			wchar_t fname[256]{};
			myswprintf(fname, L"./single/%ls", mainGame->open_file_name);
			slen = BufferIO::EncodeUTF8(fname, filename);
			if(!preload_script(pduel, filename))
				slen = 0;
		}
	} else {
		const wchar_t* name = mainGame->lstSinglePlayList->getListItem(mainGame->lstSinglePlayList->getSelected());
		wchar_t fname[256]{};
		myswprintf(fname, L"./single/%ls", name);
		slen = BufferIO::EncodeUTF8(fname, filename);
		if(!preload_script(pduel, filename))
			slen = 0;
	}
	if(slen == 0) {
		end_duel(pduel);
		return;
	}
	mainGame->gMutex.lock();
	mainGame->HideElement(mainGame->wSinglePlay);
	mainGame->ClearCardInfo();
	mainGame->wCardImg->setVisible(true);
	mainGame->wInfos->setVisible(true);
	mainGame->btnLeaveGame->setVisible(true);
	mainGame->btnLeaveGame->setText(dataManager.GetSysString(1210));
	mainGame->wPhase->setVisible(true);
	mainGame->dField.Clear();
	mainGame->dInfo.isFirst = true;
	mainGame->dInfo.isStarted = true;
	mainGame->dInfo.isFinished = false;
	mainGame->dInfo.isSingleMode = true;
	mainGame->device->setEventReceiver(&mainGame->dField);
	mainGame->gMutex.unlock();
	std::vector<unsigned char> engineBuffer;
	engineBuffer.resize(SIZE_MESSAGE_BUFFER);
	is_closing = false;
	is_continuing = true;
	int len = get_message(pduel, engineBuffer.data());
	if (len > 0)
		is_continuing = SinglePlayAnalyze(engineBuffer.data(), len);
	last_replay.BeginRecord();
	last_replay_response_size = 0;
	last_replay.WriteHeader(rh);
	uint16_t host_name[20]{};
	BufferIO::CopyCharArray(mainGame->dInfo.hostname, host_name);
	last_replay.WriteData(host_name, sizeof host_name, false);
	uint16_t client_name[20]{};
	BufferIO::CopyCharArray(mainGame->dInfo.clientname, client_name);
	last_replay.WriteData(client_name, sizeof client_name, false);
	last_replay.WriteInt32(start_lp, false);
	last_replay.WriteInt32(start_hand, false);
	last_replay.WriteInt32(draw_count, false);
	last_replay.WriteInt32(opt, false);
	last_replay.Write<uint16_t>(slen, false);
	last_replay.WriteData(filename, slen, false);
	last_replay.Flush();
	start_duel(pduel, opt);
	while (is_continuing) {
		unsigned int result = process(pduel);
		len = result & PROCESSOR_BUFFER_LEN;
		if (len > 0) {
			if (len > (int)engineBuffer.size())
				engineBuffer.resize(len);
			get_message(pduel, engineBuffer.data());
			is_continuing = SinglePlayAnalyze(engineBuffer.data(), len);
		}
	}
	last_replay.EndRecord();
	mainGame->gMutex.lock();
	time_t nowtime = std::time(nullptr);
	wchar_t timetext[40];
	std::wcsftime(timetext, sizeof timetext / sizeof timetext[0], L"%Y-%m-%d %H-%M-%S", std::localtime(&nowtime));
	mainGame->ebRSName->setText(timetext);
	if(!mainGame->chkAutoSaveReplay->isChecked()) {
		mainGame->wReplaySave->setText(dataManager.GetSysString(1340));
		mainGame->PopupElement(mainGame->wReplaySave);
		mainGame->gMutex.unlock();
		mainGame->replaySignal.Reset();
		mainGame->replaySignal.Wait();
	} else {
		mainGame->actionParam = 1;
		wchar_t msgbuf[256];
		myswprintf(msgbuf, dataManager.GetSysString(1367), timetext);
		mainGame->SetStaticText(mainGame->stACMessage, 310, mainGame->guiFont, msgbuf);
		mainGame->PopupElement(mainGame->wACMessage, 20);
		mainGame->gMutex.unlock();
		mainGame->WaitFrameSignal(30);
	}
	if(mainGame->actionParam)
		last_replay.SaveReplay(mainGame->ebRSName->getText());
	end_duel(pduel);
	if(!is_closing) {
		mainGame->gMutex.lock();
		mainGame->dInfo.isStarted = false;
		mainGame->dInfo.isInDuel = false;
		mainGame->dInfo.isFinished = true;
		mainGame->dInfo.isSingleMode = false;
		mainGame->gMutex.unlock();
		mainGame->closeDoneSignal.Reset();
		mainGame->closeSignal.Set();
		mainGame->closeDoneSignal.Wait();
		mainGame->gMutex.lock();
		mainGame->ShowElement(mainGame->wSinglePlay);
		mainGame->stTip->setVisible(false);
		mainGame->device->setEventReceiver(&mainGame->menuHandler);
		mainGame->gMutex.unlock();
		if(mainGame->exit_on_return)
			mainGame->device->closeDevice();
	}
}
bool SingleMode::SinglePlayAnalyze(unsigned char* msg, unsigned int len) {
	unsigned char* offset, * pbuf = msg;
	int player, count;
	while (pbuf - msg < (int)len) {
		if(is_closing || !is_continuing)
			return false;
		offset = pbuf;
		mainGame->dInfo.curMsg = BufferIO::Read<uint8_t>(pbuf);
		switch (mainGame->dInfo.curMsg) {
		case MSG_RETRY: {
			if(!is_training && last_replay_response_size) {
				last_replay.RemoveData(last_replay_response_size);
				last_replay_response_size = 0;
			}
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_HINT: {
			int type = BufferIO::Read<uint8_t>(pbuf);
			player = BufferIO::Read<uint8_t>(pbuf);
			/*int data = */BufferIO::Read<int32_t>(pbuf);
			switch (type) {
			case HINT_EVENT:
			case HINT_MESSAGE:
			case HINT_SELECTMSG:
			case HINT_EFFECT: {
				if(player == 0)
					DuelClient::ClientAnalyze(offset, pbuf - offset);
				break;
			}
			case HINT_OPSELECTED:
			case HINT_NUMBER:
			case HINT_RACE:
			case HINT_ATTRIB:
			case HINT_CODE: {
				if(player == 1)
					DuelClient::ClientAnalyze(offset, pbuf - offset);
				break;
			}
			case HINT_CARD:
			case HINT_ZONE: {
				DuelClient::ClientAnalyze(offset, pbuf - offset);
				break;
			}
			}
			break;
		}
		case MSG_WIN: {
			pbuf += 2;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			return false;
		}
		case MSG_SELECT_BATTLECMD: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 11;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 8 + 2;
			SinglePlayRefresh();
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_IDLECMD: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 11 + 3;
			SinglePlayRefresh();
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_EFFECTYN: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 12;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_YESNO: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 4;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_OPTION: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_CARD:
		case MSG_SELECT_TRIBUTE: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 3;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 8;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_UNSELECT_CARD: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 4;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 8;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 8;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_CHAIN: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 9 + count * 14;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_PLACE:
		case MSG_SELECT_DISFIELD: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			const uint32_t place_flag = BufferIO::Read<uint32_t>(pbuf);
			unsigned char place_response[SIZE_RETURN_VALUE]{};
			if(is_training && player == 1 && AutoTrainingPlace(player, count, place_flag, place_response)) {
				training_duel->Respond(place_response, count ? count * 3 : 3);
				break;
			}
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_POSITION: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 5;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_COUNTER: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 4;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 9;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SELECT_SUM: {
			pbuf++;
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 6;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 11;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 11;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_SORT_CARD: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_CONFIRM_DECKTOP: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CONFIRM_EXTRATOP: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CONFIRM_CARDS: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 1;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 7;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SHUFFLE_DECK: {
			player = BufferIO::Read<uint8_t>(pbuf);
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefreshDeck(player);
			break;
		}
		case MSG_SHUFFLE_HAND: {
			/*int oplayer = */BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SHUFFLE_EXTRA: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_REFRESH_DECK: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SWAP_GRAVE_DECK: {
			player = BufferIO::Read<uint8_t>(pbuf);
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefreshGrave(player);
			break;
		}
		case MSG_REVERSE_DECK: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefreshDeck(0);
			SinglePlayRefreshDeck(1);
			break;
		}
		case MSG_DECK_TOP: {
			pbuf += 6;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SHUFFLE_SET_CARD: {
			pbuf++;
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_NEW_TURN: {
			if(is_training) training_duel->BeginPhase();
			player = BufferIO::Read<uint8_t>(pbuf);
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_NEW_PHASE: {
			if(is_training) training_duel->BeginPhase();
			pbuf += 2;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_MOVE: {
			int pc = pbuf[4];
			int pl = pbuf[5];
			/*int ps = pbuf[6];*/
			/*int pp = pbuf[7];*/
			int cc = pbuf[8];
			int cl = pbuf[9];
			int cs = pbuf[10];
			/*int cp = pbuf[11];*/
			pbuf += 16;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			if(cl && !(cl & LOCATION_OVERLAY) && (pl != cl || pc != cc))
				SinglePlayRefreshSingle(cc, cl, cs);
			break;
		}
		case MSG_POS_CHANGE: {
			pbuf += 9;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SET: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SWAP: {
			pbuf += 16;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_FIELD_DISABLED: {
			pbuf += 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SUMMONING: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SUMMONED: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_SPSUMMONING: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_SPSUMMONED: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_FLIPSUMMONING: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_FLIPSUMMONED: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_CHAINING: {
			pbuf += 16;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CHAINED: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_CHAIN_SOLVING: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CHAIN_SOLVED: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_CHAIN_END: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			SinglePlayRefreshDeck(0);
			SinglePlayRefreshDeck(1);
			break;
		}
		case MSG_CHAIN_NEGATED: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CHAIN_DISABLED: {
			pbuf++;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CARD_SELECTED:
		case MSG_RANDOM_SELECTED: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_BECOME_TARGET: {
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_DRAW: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_DAMAGE: {
			pbuf += 5;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_RECOVER: {
			pbuf += 5;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_EQUIP: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_LPUPDATE: {
			pbuf += 5;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_UNEQUIP: {
			pbuf += 4;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CARD_TARGET: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_CANCEL_TARGET: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_PAY_LPCOST: {
			pbuf += 5;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_ADD_COUNTER: {
			pbuf += 7;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_REMOVE_COUNTER: {
			pbuf += 7;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_ATTACK: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_BATTLE: {
			pbuf += 26;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_ATTACK_DISABLED: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_DAMAGE_STEP_START: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_DAMAGE_STEP_END: {
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefresh();
			break;
		}
		case MSG_MISSED_EFFECT: {
			pbuf += 8;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_TOSS_COIN: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_TOSS_DICE: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_ROCK_PAPER_SCISSORS: {
			player = BufferIO::Read<uint8_t>(pbuf);
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_HAND_RES: {
			pbuf += 1;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_ANNOUNCE_RACE: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 5;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_ANNOUNCE_ATTRIB: {
			player = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 5;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_ANNOUNCE_CARD:
		case MSG_ANNOUNCE_NUMBER: {
			player = BufferIO::Read<uint8_t>(pbuf);
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += 4 * count;
			if(!AnalyzeInput(offset, pbuf - offset))
				return is_continuing;
			break;
		}
		case MSG_CARD_HINT: {
			pbuf += 9;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_PLAYER_HINT: {
			pbuf += 6;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			break;
		}
		case MSG_TAG_SWAP: {
			player = pbuf[0];
			pbuf += pbuf[2] * 4 + pbuf[4] * 4 + 9;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayRefreshDeck(player);
			SinglePlayRefreshExtra(player);
			break;
		}
		case MSG_MATCH_KILL: {
			pbuf += 4;
			break;
		}
		case MSG_RELOAD_FIELD: {
			pbuf++;
			for(int p = 0; p < 2; ++p) {
				pbuf += 4;
				for(int seq = 0; seq < 7; ++seq) {
					int val = BufferIO::Read<uint8_t>(pbuf);
					if(val)
						pbuf += 2;
				}
				for(int seq = 0; seq < 8; ++seq) {
					int val = BufferIO::Read<uint8_t>(pbuf);
					if(val)
						pbuf++;
				}
				pbuf += 6;
			}
			count = BufferIO::Read<uint8_t>(pbuf);
			pbuf += count * 15;
			DuelClient::ClientAnalyze(offset, pbuf - offset);
			SinglePlayReload();
			mainGame->gMutex.lock();
			mainGame->dField.RefreshAllCards();
			mainGame->gMutex.unlock();
			break;
		}
		case MSG_AI_NAME: {
			char namebuf[SIZE_AI_NAME]{};
			wchar_t wname[20]{};
			int name_len = BufferIO::Read<uint16_t>(pbuf);
			if (name_len + 1 <= (int)sizeof namebuf) {
				std::memcpy(namebuf, pbuf, name_len);
				namebuf[name_len] = 0;
			}
			pbuf += name_len + 1;
			BufferIO::DecodeUTF8(namebuf, wname);
			BufferIO::CopyCharArray(wname, mainGame->dInfo.clientname);
			break;
		}
		case MSG_SHOW_HINT: {
			char msgbuf[SIZE_HINT_MSG]{};
			wchar_t msg[SIZE_HINT_MSG]{};
			int msg_len = BufferIO::Read<uint16_t>(pbuf);
			if (msg_len + 1 <= (int)sizeof msgbuf) {
				std::memcpy(msgbuf, pbuf, msg_len);
				msgbuf[msg_len] = 0;
			}
			pbuf += msg_len + 1;
			BufferIO::DecodeUTF8(msgbuf, msg);
			mainGame->gMutex.lock();
			mainGame->SetStaticText(mainGame->stMessage, 310, mainGame->guiFont, msg);
			mainGame->PopupElement(mainGame->wMessage);
			mainGame->gMutex.unlock();
			mainGame->actionSignal.Reset();
			mainGame->actionSignal.Wait();
			break;
		}
		}
	}
	return is_continuing;
}
inline void SingleMode::ReloadLocation(int player, int location, int flag, std::vector<unsigned char>& queryBuffer) {
	query_field_card(pduel, player, location, flag, queryBuffer.data(), 0);
	mainGame->dField.UpdateFieldCard(mainGame->LocalPlayer(player), location, queryBuffer.data());
}
void SingleMode::SinglePlayRefresh(int flag) {
	std::vector<unsigned char> queryBuffer;
	queryBuffer.resize(SIZE_QUERY_BUFFER);
	ReloadLocation(0, LOCATION_MZONE, flag, queryBuffer);
	ReloadLocation(1, LOCATION_MZONE, flag, queryBuffer);
	ReloadLocation(0, LOCATION_SZONE, flag, queryBuffer);
	ReloadLocation(1, LOCATION_SZONE, flag, queryBuffer);
	ReloadLocation(0, LOCATION_HAND, flag, queryBuffer);
	ReloadLocation(1, LOCATION_HAND, flag, queryBuffer);
}
void SingleMode::SingleRefreshLocation(int player, int location, int flag) {
	std::vector<unsigned char> queryBuffer;
	queryBuffer.resize(SIZE_QUERY_BUFFER);
	ReloadLocation(player, location, flag, queryBuffer);
}
inline void SingleMode::SinglePlayRefreshHand(int player, int flag) {
	SingleRefreshLocation(player, LOCATION_HAND, flag);
}
inline void SingleMode::SinglePlayRefreshGrave(int player, int flag) {
	SingleRefreshLocation(player, LOCATION_GRAVE, flag);
}
inline void SingleMode::SinglePlayRefreshDeck(int player, int flag) {
	SingleRefreshLocation(player, LOCATION_DECK, flag);
}
inline void SingleMode::SinglePlayRefreshExtra(int player, int flag) {
	SingleRefreshLocation(player, LOCATION_EXTRA, flag);
}
void SingleMode::SinglePlayRefreshSingle(int player, int location, int sequence, int flag) {
	unsigned char queryBuffer[0x1000];
	/*int len = */query_card(pduel, player, location, sequence, flag, queryBuffer, 0);
	mainGame->dField.UpdateCard(mainGame->LocalPlayer(player), location, sequence, queryBuffer);
}
void SingleMode::SinglePlayReload() {
	std::vector<unsigned char> queryBuffer;
	queryBuffer.resize(SIZE_QUERY_BUFFER);
	unsigned int flag = 0xffdfff;
	ReloadLocation(0, LOCATION_MZONE, flag, queryBuffer);
	ReloadLocation(1, LOCATION_MZONE, flag, queryBuffer);
	ReloadLocation(0, LOCATION_SZONE, flag, queryBuffer);
	ReloadLocation(1, LOCATION_SZONE, flag, queryBuffer);
	ReloadLocation(0, LOCATION_HAND, flag, queryBuffer);
	ReloadLocation(1, LOCATION_HAND, flag, queryBuffer);

	ReloadLocation(0, LOCATION_DECK, flag, queryBuffer);
	ReloadLocation(1, LOCATION_DECK, flag, queryBuffer);
	ReloadLocation(0, LOCATION_EXTRA, flag, queryBuffer);
	ReloadLocation(1, LOCATION_EXTRA, flag, queryBuffer);
	ReloadLocation(0, LOCATION_GRAVE, flag, queryBuffer);
	ReloadLocation(1, LOCATION_GRAVE, flag, queryBuffer);
	ReloadLocation(0, LOCATION_REMOVED, flag, queryBuffer);
	ReloadLocation(1, LOCATION_REMOVED, flag, queryBuffer);
}
uint32_t SingleMode::MessageHandler(intptr_t fduel, uint32_t type) {
	if(is_training && training_duel && training_duel->Handle() && fduel != training_duel->Handle()) return 0; // Silent candidate replay.
	char msgbuf[1024];
	get_log_message(fduel, msgbuf);
	mainGame->AddDebugMsg(msgbuf);
	return 0;
}

}

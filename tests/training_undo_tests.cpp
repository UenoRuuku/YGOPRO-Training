#include "../gframe/training_duel.h"
#include "../gframe/training_setup.h"
#include "../gframe/replay.h"
#include "../gframe/resource_manager.h"
#include <fstream>
#include <memory>
#include <clocale>
#include "../gframe/file_system.h"
#ifdef _WIN32
#include <direct.h>
#else
#include <unistd.h>
#define _getcwd getcwd
#define _chdir chdir
#endif
#include "../ocgcore/ocgapi.h"
#include "../ocgcore/duel.h"
#include "../ocgcore/field.h"
#include "../ocgcore/card.h"
#include "../ocgcore/effect.h"
#include <sqlite3.h>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
using namespace ygo;
namespace {
std::unordered_map<uint32_t, card_data> database;
constexpr uint32_t NORMAL = 91152256, POT = 55144522, ASH = 14558127, RELOAD = 22589918, COST = 99000001;
std::unique_ptr<ResourceManager> resourceFixture;
bool diverge = false;
int logs = 0;
void Check(bool condition, const std::string& message) {
	if(!condition) throw std::runtime_error(message);
}
uint32_t ReadCard(uint32_t code, card_data* data) {
	auto it = database.find(code);
	if(it == database.end()) { data->clear(); return 0; }
	*data = it->second;
	if(diverge && code == NORMAL) data->attack += 1;
	return 0;
}
uint32_t Log(intptr_t handle, uint32_t) {
	char text[1024]{};
	get_log_message(handle, text);
	std::cerr << "CORE: " << text << '\n';
	++logs;
	return 0;
}
// A controlled fixture adds a mandatory LP + discard cost and a later target.
// All other cards, scripts and AI decisions use the real database and scripts.
uint8_t* ReadScript(const char* name, int* length) {
	static const char fixture[] = R"lua(
function c99000001.initial_effect(c)
 local e=Effect.CreateEffect(c)
 e:SetType(EFFECT_TYPE_ACTIVATE)
 e:SetCode(EVENT_FREE_CHAIN)
 e:SetCategory(CATEGORY_DRAW)
 e:SetProperty(EFFECT_FLAG_CARD_TARGET)
 e:SetCost(c99000001.cost)
 e:SetTarget(c99000001.target)
 e:SetOperation(c99000001.operation)
 c:RegisterEffect(e)
end
function c99000001.cost(e,tp,eg,ep,ev,re,r,rp,chk)
 if chk==0 then return Duel.CheckLPCost(tp,500) and Duel.IsExistingMatchingCard(Card.IsDiscardable,tp,LOCATION_HAND,0,2,e:GetHandler()) end
 Duel.PayLPCost(tp,500)
 local g=Duel.SelectMatchingCard(tp,Card.IsDiscardable,tp,LOCATION_HAND,0,1,1,e:GetHandler())
 Duel.SendtoGrave(g,REASON_COST+REASON_DISCARD)
end
function c99000001.target(e,tp,eg,ep,ev,re,r,rp,chk,chkc)
 if chkc then return chkc:IsLocation(LOCATION_HAND) end
 if chk==0 then return true end
 local g=Duel.SelectMatchingCard(tp,aux.TRUE,tp,LOCATION_HAND,0,1,1,e:GetHandler())
 Duel.SetTargetCard(g)
 Duel.SetOperationInfo(0,CATEGORY_DRAW,nil,0,tp,1)
end
function c99000001.operation(e,tp) Duel.Draw(tp,1,REASON_EFFECT) end
)lua";
	if(std::strstr(name, "c99000001.lua")) {
		*length = static_cast<int>(sizeof(fixture) - 1);
		return reinterpret_cast<uint8_t*>(const_cast<char*>(fixture));
	}
    if(resourceFixture) {
        std::string relative=name;
        if(relative.find("./")==0) relative.erase(0,2);
        auto bytes=resourceFixture->ReadScript(relative);
        if(!bytes) return nullptr;
        *length=(int)bytes->size();return const_cast<uint8_t*>(bytes->data());
    }
	return default_script_reader(name, length);
}
void LoadDatabase() {
	sqlite3* db = nullptr;
	Check(sqlite3_open_v2(resourceFixture?resourceFixture->LogicPath("cards.cdb").c_str():"cards.cdb", &db, SQLITE_OPEN_READONLY, nullptr) == SQLITE_OK, "Open local cards.cdb");
	sqlite3_stmt* statement = nullptr;
	Check(sqlite3_prepare_v2(db, "SELECT id,alias,setcode,type,atk,def,level,race,attribute FROM datas", -1, &statement, nullptr) == SQLITE_OK, "Read cards");
	while(sqlite3_step(statement) == SQLITE_ROW) {
		card_data data;
		data.code = sqlite3_column_int(statement, 0);
		data.alias = sqlite3_column_int(statement, 1);
		write_setcode(data.setcode, sqlite3_column_int64(statement, 2));
		data.type = sqlite3_column_int(statement, 3);
		data.attack = sqlite3_column_int(statement, 4);
		data.defense = sqlite3_column_int(statement, 5);
		uint32_t level = sqlite3_column_int(statement, 6);
		data.level = level & 0xff;
		data.lscale = level >> 24;
		data.rscale = (level >> 16) & 0xff;
		data.race = sqlite3_column_int(statement, 7);
		data.attribute = sqlite3_column_int(statement, 8);
		if(data.type & TYPE_LINK) { data.link_marker = data.defense; data.defense = 0; }
		database[data.code] = data;
	}
	sqlite3_finalize(statement);
	sqlite3_close(db);
	card_data fixture = database.at(POT);
	fixture.code = COST;
	fixture.alias = 0;
	database[COST] = fixture;
}
TrainingConfig Config(std::vector<uint32_t> first = {NORMAL, NORMAL, NORMAL, NORMAL, NORMAL}) {
	TrainingConfig config;
	config.fixed_hand = true;
	config.policy = DUEL_TRAINING_PASSIVE;
	config.player_main = first;
	for(int i = 0; i < 25; ++i) config.player_main.push_back(NORMAL);
	config.opponent_main.assign(30, NORMAL);
	return config;
}
std::array<uint32_t, SEED_COUNT> Seed() { return {{1,2,3,4,5,6,7,8}}; }
field& Field(TrainingDuel& session) { return *reinterpret_cast<duel*>(session.Handle())->game_field; }
void Respond(TrainingDuel& session, int32_t value) {
	session.Respond(reinterpret_cast<uint8_t*>(&value), sizeof(value));
}
int Wait(TrainingDuel& session) {
	for(int i = 0; i < 5000; ++i) {
		const auto& frame = session.Step();
		Check(frame.messages != std::vector<uint8_t>{MSG_RETRY}, "Unexpected MSG_RETRY");
		Check(!(frame.result & PROCESSOR_END), "Unexpected end of duel");
		if(frame.result & PROCESSOR_WAITING) {
			auto& units = Field(session).core.units;
			Check(!units.empty(), "Waiting without processor");
			return units.front().type;
		}
	}
	throw std::runtime_error("Exceeded processing budget");
}
void Answer(TrainingDuel& session, int type) {
	auto unit = Field(session).core.units.front();
	switch(type) {
	case PROCESSOR_SELECT_CHAIN: Respond(session, -1); break;
	case PROCESSOR_SELECT_EFFECTYN:
	case PROCESSOR_SELECT_YESNO:
	case PROCESSOR_SELECT_OPTION: Respond(session, 0); break;
	case PROCESSOR_SELECT_POSITION: {
		int positions = (unit.arg1 >> 16) & 15;
		Respond(session, positions & -positions);
		break;
	}
	case PROCESSOR_SELECT_PLACE:
	case PROCESSOR_SELECT_DISFIELD: {
		std::vector<uint8_t> response;
		for(int bit = 0; bit < 32 && response.size() < static_cast<size_t>(unit.arg3 * 3); ++bit) {
			if(static_cast<uint32_t>(unit.arg2) & (1u << bit)) continue;
			int side = bit / 16, location = (bit % 16 >= 8) ? LOCATION_SZONE : LOCATION_MZONE;
			response.push_back(static_cast<uint8_t>(side ? 1 - unit.arg1 : unit.arg1));
			response.push_back(static_cast<uint8_t>(location));
			response.push_back(static_cast<uint8_t>(bit % 8));
		}
		if(!unit.arg3) response.assign(3, 0);
		Check(response.size() == static_cast<size_t>(std::max(1u, unit.arg3) * 3), "No legal placement");
		session.Respond(response.data(), response.size());
		break;
	}
	case PROCESSOR_SELECT_CARD: {
		const uint8_t minimum = unit.arg2 & 0xff;
		std::vector<uint8_t> response{minimum};
		for(uint8_t i = 0; i < minimum; ++i) response.push_back(i);
		session.Respond(response.data(), response.size());
		break;
	}
	default: throw std::runtime_error("Unhandled prompt processor " + std::to_string(type));
	}
}
void Idle(TrainingDuel& session) {
	for(int i = 0; i < 200; ++i) {
		int type = Wait(session);
		if(type == PROCESSOR_SELECT_IDLECMD) return;
		Answer(session, type);
	}
	throw std::runtime_error("Idle command not reached");
}
void Activate(TrainingDuel& session, uint32_t code) {
	auto& chains = Field(session).core.select_chains;
	for(size_t i = 0; i < chains.size(); ++i)
		if(chains[i].triggering_effect->get_handler()->data.code == code) {
			Respond(session, static_cast<int32_t>((i << 16) | 5));
			return;
		}
	throw std::runtime_error("Activation unavailable: " + std::to_string(code));
}
void Undo(TrainingDuel& session, size_t target) {
	std::string error;
	Check(session.Undo(target, {}, error), "Undo failed: " + error);
	Check(TrainingDuel::FieldState(session.Handle()) == session.Checkpoints().at(target).field, "Restored field mismatch");
}
void VerifySavedReplay(TrainingDuel& session, const char* label);
void ExtraDeckTest() {
    auto extra=BuildTrainingOpponentExtra(database);
    Check(extra.size()==15,"Opponent must receive fifteen vanilla extra monsters");
    std::unordered_map<uint32_t,int> copies;
    for(auto code:extra) {
        const auto& data=database.at(code);
        Check((data.type&TYPE_MONSTER) && (data.type&(TYPE_FUSION|TYPE_SYNCHRO|TYPE_XYZ|TYPE_LINK))
            && !(data.type&(TYPE_EFFECT|TYPE_PENDULUM|TYPE_TOKEN)) && !data.alias,"Opponent extra contains an invalid/effect monster");
        Check(++copies[code]<=3,"Opponent extra exceeds three copies");
    }
    auto config=Config();config.player_extra={extra.front(),extra.back()};config.opponent_extra=extra;
    TrainingDuel session(config,Seed());session.Start();Idle(session);
    Check(query_field_count(session.Handle(),0,LOCATION_EXTRA)==2,"Player extra was lost at startup");
    Check(query_field_count(session.Handle(),1,LOCATION_EXTRA)==15,"Opponent extra was not loaded");
    // This is the initial query used by the client to replace MSG_START's anonymous cards.
    unsigned char buffer[0x10000]{};
    int length=query_field_card(session.Handle(),0,LOCATION_EXTRA,0x181fff,buffer,0);
    size_t offset=0,index=0;
    while(offset<(size_t)length) {
        int32_t size=0,flags=0;uint32_t code=0;
        std::memcpy(&size,buffer+offset,4);std::memcpy(&flags,buffer+offset+4,4);
        Check(size>=12 && offset+size<=(size_t)length && (flags&QUERY_CODE),"Startup extra query must contain visible card codes");
        std::memcpy(&code,buffer+offset+8,4);
        Check(code==Field(session).player[0].list_extra.at(index)->data.code,"Startup extra query lost a player card identity");
        Check(Field(session).player[0].list_extra.at(index)->current.position&POS_FACEDOWN,"Browsing must not change core extra positions");
        offset+=size;++index;
    }
    Check(index==2,"Both player extra cards must be readable");
    auto checkpoint=session.MarkCheckpoint();Respond(session,0);Idle(session);Undo(session,checkpoint);
    Check(query_field_count(session.Handle(),1,LOCATION_EXTRA)==15,"Undo lost opponent extra cards");
    Respond(session,3);Idle(session);VerifySavedReplay(session,"visible local extra and fifteen vanilla opponent extra cards");
    std::cout<<"PASS startup extra card identities, vanilla opponent extra, undo and replay\n";
}
void SummonBranchTest() {
	TrainingDuel session(Config(), Seed()); session.Start(); Idle(session);
	Check(session.UndoTarget() == TrainingDuel::NoCheckpoint, "Initial undo should be disabled");
	size_t first = session.MarkCheckpoint();
	Respond(session, 0); // normal summon, first legal monster
	Idle(session);
	Check(query_field_count(session.Handle(), 0, LOCATION_MZONE) == 1, "Normal summon did not resolve");
	size_t second = session.MarkCheckpoint();
	Respond(session, 3); // set a second monster (normally unavailable after normal summon)
	const auto& retry = session.Step();
	Check(retry.messages == std::vector<uint8_t>{MSG_RETRY}, "Expected invalid-command retry");
	Check(session.RejectResponse(), "Reject invalid response");
	Check(session.UndoTarget() == first, "Invalid response polluted undo history");
	Respond(session, 7); // end phase/turn
	Idle(session);
	Check(Field(session).infos.turn_id >= 3, "Turn transition did not complete");
	Undo(session, second);
	Check(Field(session).infos.turn_id == 1 && query_field_count(session.Handle(), 0, LOCATION_MZONE) == 1, "Phase undo failed");
	Check(session.UndoTarget() == first, "Consecutive undo target");
	Undo(session, first);
	Check(query_field_count(session.Handle(), 0, LOCATION_MZONE) == 0, "Summon was not undone");
	Respond(session, 3); Idle(session); // new branch: set instead of summon
	Check(Field(session).player[0].list_mzone[0] && Field(session).player[0].list_mzone[0]->current.position == POS_FACEDOWN_DEFENSE, "New branch not taken");
	Check(session.Checkpoints().size() == 1, "Discarded future checkpoints retained");
	Undo(session, first);
	std::cout << "PASS summon, placement, phase/turn, retry, consecutive undo and branching\n";
}
void ManualSpellPlacementTest() {
    TrainingDuel session(Config({POT,NORMAL,NORMAL,NORMAL,NORMAL}),Seed());
    session.Start();Idle(session);
    auto before=session.MarkDecision(MSG_SELECT_IDLECMD,false);
    auto setAt=[&](uint8_t sequence) {
        Respond(session,4); // Set the spell; placement must remain a player decision.
        int type=Wait(session);
        for(int i=0;type!=PROCESSOR_SELECT_PLACE && i<100;++i) {
            Answer(session,type);type=Wait(session);
        }
        Check(type==PROCESSOR_SELECT_PLACE,"Spell placement prompt was not reached");
        Check(session.MarkDecision(MSG_SELECT_PLACE,false)==TrainingDuel::NoCheckpoint
            && session.UndoTarget()==before,"Placement split the set operation's undo checkpoint");
        uint8_t response[]={0,LOCATION_SZONE,sequence};
        session.Respond(response,sizeof(response));Idle(session);
        auto* placed=Field(session).player[0].list_szone[sequence];
        Check(placed && placed->data.code==POT,"Spell ignored the player's chosen zone");
    };
    setAt(3);
    VerifySavedReplay(session,"manual spell placement in fourth zone");
    Undo(session,before);
    Check(!Field(session).player[0].list_szone[3],"Undo did not clear chosen spell zone");
    setAt(1);
    Check(!Field(session).player[0].list_szone[3],"New placement retained the abandoned zone");
    VerifySavedReplay(session,"spell placement branch in second zone");
    std::cout<<"PASS manual spell placement, grouped undo, alternate zone and saved replay\n";
}
void DrawShuffleTest() {
	auto config = Config({RELOAD, POT, NORMAL, NORMAL, NORMAL});
	// Include several distinct cards so shuffled deck and hand order are observable.
	for(int i = 0; i < 8; ++i) config.player_main.push_back(i % 2 ? POT : RELOAD);
	TrainingDuel session(config, Seed()); session.Start(); Idle(session);
	size_t start = session.MarkCheckpoint();
	Activate(session, RELOAD); Idle(session);
	auto result = TrainingDuel::FieldState(session.Handle());
	Undo(session, start);
	Activate(session, RELOAD); Idle(session);
	Check(TrainingDuel::FieldState(session.Handle()) == result, "Shuffle/draw RNG changed after undo");
	auto after = session.MarkCheckpoint();
	Respond(session, 0); Idle(session);
	Undo(session, after); // Replay across actual shuffle/draw, not just restore before it.
	VerifySavedReplay(session, "real Reload shuffle/draw RNG");
	std::cout << "PASS real Reload script, shuffle/draw determinism and replay across RNG\n";
}
void CostTest() {
	TrainingDuel session(Config({COST, NORMAL, NORMAL, NORMAL, NORMAL}), Seed()); session.Start(); Idle(session);
	auto start = session.MarkDecision(MSG_SELECT_IDLECMD, false);
	Activate(session, COST);
	bool at_target = false;
	for(int i = 0; i < 100; ++i) {
		int type = Wait(session);
		if(type == PROCESSOR_SELECT_CARD && Field(session).player[0].lp == 7500
				&& !Field(session).player[0].list_grave.empty()) { at_target = true; break; }
		Check(session.MarkDecision(type == PROCESSOR_SELECT_CARD ? MSG_SELECT_CARD : MSG_SELECT_CHAIN,
			type != PROCESSOR_SELECT_CARD) == TrainingDuel::NoCheckpoint, "Nested cost/auto response created operation");
		Answer(session, type);
	}
	Check(at_target, "LP/discard cost and target fixture not reached");
	VerifySavedReplay(session, "surrender during target selection after LP/discard costs");
	Check(session.MarkDecision(MSG_SELECT_CARD, false) == TrainingDuel::NoCheckpoint
		&& session.UndoTarget() == start, "Target selection split the operation");
	Undo(session, start);
	Check(Field(session).player[0].lp == 8000 && Field(session).player[0].list_grave.empty(), "Partial activation cost not undone");
	Activate(session, COST); Idle(session);
	Check(Field(session).player[0].lp == 7500, "Cost operation did not complete");
	Undo(session, start);
	std::cout << "PASS undo during target selection and after LP/discard cost resolution\n";
}
void HandTrapTest(uint8_t behavior, uint32_t target, bool expect_negate) {
	auto config = Config({POT, NORMAL, NORMAL, NORMAL, NORMAL});
	config.opponent_main[0] = ASH;
	config.policy = DUEL_TRAINING_RULES | DUEL_TRAINING_PASSIVE;
	config.rules.push_back({ASH, target, behavior, 0xff, 0});
	TrainingDuel session(config, Seed()); session.Start(); Idle(session);
	auto start = session.MarkCheckpoint();
	size_t hand = Field(session).player[0].list_hand.size();
	Activate(session, POT); Idle(session);
	Check(Field(session).player[0].list_hand.size() == hand - 1 + (expect_negate ? 0 : 2), "Training hand trap decision differs");
	Check(query_field_count(session.Handle(), 1, LOCATION_GRAVE) == (expect_negate ? 1 : 0), "Ash cost differs");
	VerifySavedReplay(session, "training hand-trap rule and automatic opponent response");
	auto after = session.MarkCheckpoint();
	Respond(session, 0); Idle(session);
	Undo(session, after); // Candidate must reproduce the opponent's decision and chain.
	Undo(session, start);
	Check(query_field_count(session.Handle(), 1, LOCATION_GRAVE) == 0, "Opponent hand trap not restored");
	std::cout << "PASS Ash training rule " << static_cast<int>(behavior) << ", negate=" << expect_negate << '\n';
}
void AttackTest() {
	TrainingDuel session(Config(), Seed()); session.Start(); Idle(session);
	session.MarkCheckpoint(); Respond(session, 0); Idle(session);
	Respond(session, 7); Idle(session); // Reach our second turn with a monster.
	auto main_phase = session.MarkCheckpoint();
	Respond(session, 6); // enter battle phase
	int type = Wait(session);
	for(int i = 0; type != PROCESSOR_SELECT_BATTLECMD && i < 100; ++i) {
		Answer(session, type); type = Wait(session);
	}
	Check(type == PROCESSOR_SELECT_BATTLECMD, "Battle command unavailable");
	auto attack = session.MarkCheckpoint();
	int lp = Field(session).player[1].lp;
	Respond(session, 1); // attack with first monster
	type = Wait(session);
	for(int i = 0; type != PROCESSOR_SELECT_BATTLECMD && i < 100; ++i) {
		Answer(session, type); type = Wait(session);
	}
	Check(Field(session).player[1].lp < lp, "Attack caused no damage");
	VerifySavedReplay(session, "attack, damage and battle phase");
	Undo(session, attack);
	Check(Field(session).player[1].lp == lp && Field(session).core.attackable_cards.size() == 1, "Attack/LP/attack availability not restored");
	Undo(session, main_phase);
	Check(Field(session).infos.phase == PHASE_MAIN1, "Battle phase transition not undone");
	std::cout << "PASS attack, damage, attack availability and battle phase undo\n";
}
void InitialShuffleTest() {
	auto config = Config({POT, RELOAD, NORMAL, NORMAL, NORMAL});
	config.fixed_hand = false;
	TrainingDuel first(config, Seed()); first.Start(); Idle(first);
	auto state = TrainingDuel::FieldState(first.Handle());
	TrainingDuel second(config, Seed()); second.Start(); Idle(second);
	Check(TrainingDuel::FieldState(second.Handle()) == state, "Initial shuffled order not reproducible");
	std::cout << "PASS shuffled initial setup with fixed seed\n";
}
void OpponentChainDecisionTest() {
	auto config = Config({ASH, NORMAL, NORMAL, NORMAL, NORMAL});
	config.opponent_main.assign(30, POT);
	config.policy = DUEL_TRAINING_AUTO_ACTIVATE;
	TrainingDuel session(config, Seed()); session.Start(); Idle(session);
	session.MarkDecision(MSG_SELECT_IDLECMD, false);
	Respond(session, 7);
	bool found = false;
	for(int i = 0; i < 200; ++i) {
		int type = Wait(session);
		if(type == PROCESSOR_SELECT_CHAIN && Field(session).infos.turn_player == 1
			&& !Field(session).core.select_chains.empty()) { found = true; break; }
		Answer(session, type);
	}
	Check(found, "Opponent-started chain response not reached");
	session.BeginPhase(); // Same reset as SinglePlayAnalyze on the new turn/phase.
	auto decision = session.MarkDecision(MSG_SELECT_CHAIN, false);
	Check(decision != TrainingDuel::NoCheckpoint && !Field(session).core.current_chain.empty(), "First response checkpoint missing");
	Respond(session, -1); // decline Ash, next Pot gives another response
	int type = Wait(session);
	for(int i = 0; type != PROCESSOR_SELECT_CHAIN && i < 200; ++i) {
		Answer(session, type); type = Wait(session);
	}
	Check(session.UndoTarget() == decision, "Opponent response undo target differs");
	Undo(session, decision);
	Check(!Field(session).core.current_chain.empty() && Field(session).infos.turn_player == 1,
		"Opponent chain/pending response not restored");
	Respond(session, 0); // Change the decision: activate Ash this time.
	std::cout << "PASS opponent-started chain and first player response checkpoint\n";
}
// Keep the recorder's _LastReplay scratch file away from normal user replays.
struct ReplayTestDirectory {
	char previous[4096]{};
	ReplayTestDirectory() {
		Check(_getcwd(previous, sizeof previous) != nullptr, "Could not read test directory");
		FileSystem::MakeDir("./build-tools");
		FileSystem::MakeDir("./build-tools/training-replay-tests");
		Check(_chdir("./build-tools/training-replay-tests") == 0, "Could not enter replay test directory");
	}
	~ReplayTestDirectory() { _chdir(previous); }
};
void VerifySavedReplay(TrainingDuel& session, const char* label) {
	Replay replay;
	{
		ReplayTestDirectory directory;
		Check(replay.RecordTraining(session, L"Player", L"Training opponent"), "Recording failed");
		Check(replay.SaveReplay(L"roundtrip"), "Saving failed");
        static int videoFixture=0;wchar_t fixture[48];std::swprintf(fixture,48,L"video-case-%02d",++videoFixture);
        Check(replay.SaveReplay(fixture), "Saving video integration fixture failed");
		Check(replay.OpenReplay(L"roundtrip.yrp"), "Opening saved replay failed");
	}
	Check(replay.players.size() == 2 && replay.players[0] == L"Player", "Replay player names differ");
	Check(replay.training_config.opponent_start_hand == session.InitialConfig().opponent_start_hand,
		"Opponent starting hand was lost");
	Check(replay.training_config.rules.size() == session.InitialConfig().rules.size(), "Training rules were lost");
	Check(replay.training_config.player_main == session.InitialConfig().player_main
		&& replay.training_config.player_extra == session.InitialConfig().player_extra,
		"Actual initial deck order was lost");
	// Exercise a normal playback and then the same restart used by replay undo.
	for(int pass = 0; pass < 2; ++pass) {
		replay.Rewind(); replay.SkipInfo();
		struct Core {
			intptr_t handle;
			~Core() { if(handle) end_duel(handle); }
		} core{replay.CreateTrainingDuel()};
		Check(core.handle != 0, "Could not reconstruct training playback core");
		start_duel(core.handle, replay.params.duel_flag);
		for(const auto& frame : session.Frames()) {
			auto result = process(core.handle);
			std::vector<uint8_t> messages(result & PROCESSOR_BUFFER_LEN);
			if(!messages.empty()) get_message(core.handle, messages.data());
			Check(result == frame.result && messages == frame.messages, "Saved replay diverged from current branch");
			if(!frame.response.empty()) {
				unsigned char response[SIZE_RETURN_VALUE]{};
				Check(replay.ReadNextResponse(response), "Missing recorded response");
				Check(std::equal(frame.response.begin(), frame.response.end(), response), "Recorded response differs");
				set_responseb(core.handle, response);
			}
		}
		Check(TrainingDuel::FieldState(core.handle) == TrainingDuel::FieldState(session.Handle()),
			"Saved replay final field differs");
		unsigned char response[SIZE_RETURN_VALUE]{};
		Check(!replay.ReadNextResponse(response), "Discarded future responses remain in saved replay");
	}
	std::cout << "PASS saved training replay: " << label << '\n';
}
void SavedReplayTest() {
	auto config = Config();
	config.fixed_hand = false;
	config.opponent_start_hand = 2;
	config.player_extra = {89631139, 23995346};
	TrainingDuel session(config, Seed()); session.Start(); Idle(session);
	VerifySavedReplay(session, "initial surrender, shuffled decks and asymmetric hands");
	auto initial = session.MarkCheckpoint();
	Respond(session, 0); Idle(session);
	VerifySavedReplay(session, "summon, automatic placement and final field");
	Undo(session, initial);
	Respond(session, 3); Idle(session);
	VerifySavedReplay(session, "undo and replace the discarded summon with a set");
}
void ReplayMetadataTest() {
	ReplayTestDirectory directory;
	Replay replay;
	auto write_fixture = [&](uint32_t flags, uint32_t version, uint32_t rules) {
		ExtendedReplayHeader header{};
		header.base.id = REPLAY_ID_YRP2; header.base.version = 0x1362;
		header.base.flag = REPLAY_UNIFORM | flags;
		replay.BeginRecord(); replay.WriteHeader(header);
		uint16_t names[40]{};
		replay.WriteData(names, sizeof names, false);
		replay.WriteInt32(8000, false); replay.WriteInt32(5, false);
		replay.WriteInt32(1, false); replay.WriteInt32(DUEL_SIMPLE_AI, false);
		for(int i = 0; i < 4; ++i) replay.WriteInt32(0, false);
		if(flags & REPLAY_TRAINING) {
			replay.Write<uint32_t>(version, false); replay.WriteInt32(2, false);
			replay.Write<uint32_t>(rules, false);
		}
		Check(replay.EndRecord() && replay.SaveReplay(L"metadata"), "Metadata fixture save failed");
	};
	write_fixture(0, 0, 0);
	Check(replay.OpenReplay(L"metadata.yrp") && replay.decks.size() == 2
		&& !(replay.pheader.base.flag & REPLAY_TRAINING), "Legacy normal replay no longer opens");
	write_fixture(REPLAY_TRAINING, 2, 0);
	Check(!replay.OpenReplay(L"metadata.yrp"), "Unknown training format version was accepted");
	write_fixture(REPLAY_TRAINING, 1, 257);
	Check(!replay.OpenReplay(L"metadata.yrp"), "Excessive training rule count was accepted");
	write_fixture(REPLAY_TRAINING, 1, 1);
	Check(!replay.OpenReplay(L"metadata.yrp"), "Truncated training rules were accepted");
	std::cout << "PASS replay metadata validation and legacy normal replay compatibility\n";
}
void FailureTest() {
	TrainingDuel session(Config(), Seed()); session.Start(); Idle(session);
	auto first = session.MarkCheckpoint(); Respond(session, 0); Idle(session);
	auto original = session.Handle();
	auto state = TrainingDuel::FieldState(original);
	auto frame_count = session.Frames().size();
	std::string error;
	Check(!session.Undo(first, [] { return true; }, error), "Cancelled undo succeeded");
	Check(!error.empty() && session.Handle() == original && TrainingDuel::FieldState(original) == state, "Cancellation changed live duel");
	diverge = true;
	Check(!session.Undo(first, {}, error), "Divergent replay succeeded");
	diverge = false;
	Check(!error.empty() && session.Handle() == original && session.Frames().size() == frame_count
		&& TrainingDuel::FieldState(original) == state, "Divergence changed live duel/history");
	// Exit/cancel can also happen partway through replay.
	int calls = 0;
	Check(!session.Undo(first, [&calls] { return ++calls > 3; }, error), "Mid-replay cancellation succeeded");
	Check(session.Handle() == original && TrainingDuel::FieldState(original) == state, "Mid-replay cancellation changed live duel");
	Undo(session, first);
	Respond(session, 3); Idle(session);
	std::cout << "PASS cancellation, mid-replay cancellation, divergence and continued play\n";
}
}
int main(int argc,char** argv) {
    std::setlocale(LC_CTYPE,".UTF-8");
	try {
        if(argc==2) {
            resourceFixture.reset(new ResourceManager(std::filesystem::u8path(argv[1])));
            std::string status;
            Check(resourceFixture->Load(status),status);
            std::cout << "Using original resources directly: " << resourceFixture->LogicPath("cards.cdb") << '\n';
        }
		LoadDatabase();
		set_card_reader(ReadCard); set_script_reader(ReadScript); set_message_handler(Log);
		ExtraDeckTest(); SummonBranchTest(); ManualSpellPlacementTest(); DrawShuffleTest(); CostTest(); AttackTest(); InitialShuffleTest();
		HandTrapTest(TRAINING_BEHAVIOR_LEGAL, 0, true);
		HandTrapTest(TRAINING_BEHAVIOR_EFFECT, POT, true);
		HandTrapTest(TRAINING_BEHAVIOR_EFFECT, RELOAD, false);
		HandTrapTest(TRAINING_BEHAVIOR_SUMMON, NORMAL, false);
		OpponentChainDecisionTest(); FailureTest(); SavedReplayTest(); ReplayMetadataTest();
		Check(logs == 0, "Card script errors occurred");
		std::cout << "ALL TRAINING UNDO TESTS PASSED\n";
		return 0;
	} catch(const std::exception& exception) {
		std::cerr << "FAIL: " << exception.what() << '\n';
		return 1;
	}
}

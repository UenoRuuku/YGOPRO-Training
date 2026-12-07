#include "training_duel.h"
#include "../ocgcore/ocgapi.h"
#include "../ocgcore/mtrandom.h"
#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace ygo {
TrainingDuel::TrainingDuel(const TrainingConfig& config, const std::array<uint32_t, SEED_COUNT>& seed)
	: config_(config), seed_(seed) {
	uint32_t shuffle_seed[SEED_COUNT + 1]{};
	std::copy(seed.begin(), seed.end(), shuffle_seed);
	shuffle_seed[SEED_COUNT] = 1;
	mtrandom random(shuffle_seed, SEED_COUNT + 1);
	if(!config_.fixed_hand) {
		random.shuffle_vector(config_.player_main);
		random.shuffle_vector(config_.opponent_main);
	}
	random.shuffle_vector(config_.player_extra);
	random.shuffle_vector(config_.opponent_extra);
}
TrainingDuel::~TrainingDuel() {
	if(duel_) end_duel(duel_);
}
intptr_t TrainingDuel::Create() const {
	return CreateCore(config_, seed_);
}
intptr_t TrainingDuel::CreateCore(const TrainingConfig& config, const std::array<uint32_t, SEED_COUNT>& initial_seed) {
	auto seed = initial_seed;
	intptr_t duel = create_duel_v2(seed.data());
	if(!duel) throw std::runtime_error("Could not create training duel");
	if(!config.rules.empty())
		set_training_plan(duel, config.rules.data(), static_cast<int32_t>(config.rules.size()));
	const int lp = config.start_lp > 0 ? config.start_lp : 8000;
	const int hand = config.start_hand >= 0 ? config.start_hand : 5;
	const int draw = config.draw_count > 0 ? config.draw_count : 1;
	set_player_info(duel, 0, lp, hand, draw);
	set_player_info(duel, 1, lp, config.opponent_start_hand >= 0 ? config.opponent_start_hand : hand, draw);
	auto load = [duel](const std::vector<uint32_t>& cards, uint8_t player, uint8_t location) {
		for(auto it = cards.rbegin(); it != cards.rend(); ++it)
			new_card(duel, *it, player, player, location, 0, POS_FACEDOWN_DEFENSE);
	};
	load(config.player_main, 0, LOCATION_DECK);
	load(config.player_extra, 0, LOCATION_EXTRA);
	load(config.opponent_main, 1, LOCATION_DECK);
	load(config.opponent_extra, 1, LOCATION_EXTRA);
	return duel;
}
void TrainingDuel::Start() {
	if(duel_) throw std::logic_error("Training duel already started");
	duel_ = Create();
	start_duel(duel_, DUEL_SIMPLE_AI | config_.policy);
}
const TrainingDuel::Frame& TrainingDuel::Step() {
	Frame frame;
	frame.result = process(duel_);
	frame.messages.resize(frame.result & PROCESSOR_BUFFER_LEN);
	if(!frame.messages.empty()) get_message(duel_, frame.messages.data());
	frames_.push_back(std::move(frame));
	return frames_.back();
}
void TrainingDuel::Respond(const uint8_t* response, size_t length) {
	if(frames_.empty() || !length || length > SIZE_RETURN_VALUE || !frames_.back().response.empty())
		throw std::logic_error("Invalid training response state");
	std::array<uint8_t, SIZE_RETURN_VALUE> buffer{};
	std::copy(response, response + length, buffer.begin());
	frames_.back().response.assign(response, response + length);
	set_responseb(duel_, buffer.data());
}
bool TrainingDuel::RejectResponse() {
	if(frames_.size() < 2 || frames_.back().messages != std::vector<uint8_t>{MSG_RETRY}
		|| frames_[frames_.size() - 2].response.empty()) return false;
	frames_.pop_back();
	frames_.back().response.clear();
	return true;
}
std::vector<uint8_t> TrainingDuel::FieldState(intptr_t duel) {
	// Uncached queries also include hand/deck order and overlay/card details.
	std::vector<uint8_t> buffer(0x100000), state;
	auto append = [&](int length) {
		state.push_back(static_cast<uint8_t>(length));
		state.push_back(static_cast<uint8_t>(length >> 8));
		state.push_back(static_cast<uint8_t>(length >> 16));
		state.push_back(static_cast<uint8_t>(length >> 24));
		state.insert(state.end(), buffer.begin(), buffer.begin() + length);
	};
	append(query_field_info(duel, buffer.data()));
	for(uint8_t player = 0; player < 2; ++player)
		for(uint8_t location : {LOCATION_DECK, LOCATION_HAND, LOCATION_MZONE, LOCATION_SZONE,
				LOCATION_GRAVE, LOCATION_REMOVED, LOCATION_EXTRA})
			append(query_field_card(duel, player, location, 0xffdfff, buffer.data(), 0));
	return state;
}
size_t TrainingDuel::MarkCheckpoint() {
	if(frames_.empty()) throw std::logic_error("Checkpoint without prompt");
	if(!checkpoints_.empty() && checkpoints_.back().frame == frames_.size() - 1)
		return checkpoints_.size() - 1;
	checkpoints_.push_back({frames_.size() - 1, FieldState(duel_)});
	return checkpoints_.size() - 1;
}
size_t TrainingDuel::MarkDecision(uint8_t prompt, bool automatic) {
	if(automatic || (operation_open_ && prompt != MSG_SELECT_IDLECMD && prompt != MSG_SELECT_BATTLECMD))
		return NoCheckpoint;
	operation_open_ = true;
	return MarkCheckpoint();
}
size_t TrainingDuel::UndoTarget() const {
	for(size_t i = checkpoints_.size(); i > 0; --i)
		if(!frames_[checkpoints_[i - 1].frame].response.empty()) return i - 1;
	return NoCheckpoint;
}
bool TrainingDuel::Undo(size_t checkpoint, const std::function<bool()>& cancelled, std::string& error) {
	if(checkpoint >= checkpoints_.size() || frames_[checkpoints_[checkpoint].frame].response.empty()) {
		error = "No completed operation to undo";
		return false;
	}
	struct Candidate {
		intptr_t handle = 0;
		~Candidate() { if(handle) end_duel(handle); }
	} candidate;
	try {
		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
		auto abort = [&]() {
			if(cancelled && cancelled()) throw std::runtime_error("Training undo cancelled");
			if(std::chrono::steady_clock::now() > deadline) throw std::runtime_error("Training undo timed out");
		};
		abort();
		candidate.handle = Create();
		start_duel(candidate.handle, DUEL_SIMPLE_AI | config_.policy);
		const size_t target = checkpoints_[checkpoint].frame;
		for(size_t i = 0; i <= target; ++i) {
			abort();
			const auto& frame = frames_[i];
			uint32_t result = process(candidate.handle);
			std::vector<uint8_t> messages(result & PROCESSOR_BUFFER_LEN);
			if(!messages.empty()) get_message(candidate.handle, messages.data());
			if(result != frame.result || messages != frame.messages)
				throw std::runtime_error("Replay diverged at process frame " + std::to_string(i));
			if(i < target && !frame.response.empty()) {
				std::array<uint8_t, SIZE_RETURN_VALUE> response{};
				std::copy(frame.response.begin(), frame.response.end(), response.begin());
				set_responseb(candidate.handle, response.data());
			}
		}
		abort();
		if(FieldState(candidate.handle) != checkpoints_[checkpoint].field)
			throw std::runtime_error("Replay field state differs from checkpoint");
		abort();
		// Everything that can fail has finished. Commit the verified replacement.
		std::swap(duel_, candidate.handle);
		frames_.resize(target + 1);
		frames_.back().response.clear();
		checkpoints_.resize(checkpoint + 1);
		operation_open_ = true;
		error.clear();
		return true;
	} catch(const std::exception& exception) {
		error = exception.what();
		return false;
	}
}
}

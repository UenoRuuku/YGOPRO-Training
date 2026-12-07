#ifndef TRAINING_DUEL_H
#define TRAINING_DUEL_H

#include <array>
#include <functional>
#include <string>
#include <vector>
#include "../ocgcore/common.h"

namespace ygo {

struct TrainingConfig {
	std::vector<uint32_t> player_main, player_extra, opponent_main, opponent_extra;
	std::vector<training_rule> rules;
	int start_lp = 8000;
	int start_hand = 5;
	int opponent_start_hand = 5;
	int draw_count = 1;
	bool fixed_hand = false;
	uint32_t policy = 0;
};

// Owned exclusively by the training worker. UI code never calls the core.
class TrainingDuel {
public:
	struct Frame {
		uint32_t result = 0;
		std::vector<uint8_t> messages;
		std::vector<uint8_t> response;
	};
	struct Checkpoint {
		size_t frame;
		std::vector<uint8_t> field;
	};
	TrainingDuel(const TrainingConfig& config, const std::array<uint32_t, SEED_COUNT>& seed);
	~TrainingDuel();
	TrainingDuel(const TrainingDuel&) = delete;
	TrainingDuel& operator=(const TrainingDuel&) = delete;
	void Start();
	const Frame& Step();
	void Respond(const uint8_t* response, size_t length);
	bool RejectResponse();
	size_t MarkCheckpoint();
	size_t MarkDecision(uint8_t prompt, bool automatic);
	void BeginPhase() { operation_open_ = false; }
	size_t UndoTarget() const;
	bool Undo(size_t checkpoint, const std::function<bool()>& cancelled, std::string& error);
	intptr_t Handle() const { return duel_; }
	const TrainingConfig& InitialConfig() const { return config_; }
	const std::array<uint32_t, SEED_COUNT>& Seed() const { return seed_; }
	static intptr_t CreateCore(const TrainingConfig& config, const std::array<uint32_t, SEED_COUNT>& seed);
	const std::vector<Frame>& Frames() const { return frames_; }
	const std::vector<Checkpoint>& Checkpoints() const { return checkpoints_; }
	static std::vector<uint8_t> FieldState(intptr_t duel);
	static constexpr size_t NoCheckpoint = static_cast<size_t>(-1);
private:
	intptr_t Create() const;
	TrainingConfig config_; // Actual initial order, shuffled exactly once.
	std::array<uint32_t, SEED_COUNT> seed_;
	intptr_t duel_ = 0;
	bool operation_open_ = false;
	std::vector<Frame> frames_;
	std::vector<Checkpoint> checkpoints_;
};
}
#endif

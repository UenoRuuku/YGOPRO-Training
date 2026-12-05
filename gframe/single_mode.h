#ifndef SINGLE_MODE_H
#define SINGLE_MODE_H

#include <cstdint>
#include <vector>
#include "replay.h"

namespace ygo {

struct TrainingConfig {
	std::vector<uint32_t> player_main;
	std::vector<uint32_t> player_extra;
	std::vector<uint32_t> opponent_main;
	std::vector<uint32_t> opponent_extra;
	std::vector<training_rule> rules;
	int start_lp = 8000;
	int start_hand = 5;
	int opponent_start_hand = 5;
	int draw_count = 1;
	bool fixed_hand = false;
	uint32_t policy = 0;
};

class SingleMode {
private:
	static intptr_t pduel;
	static bool is_closing;
	static bool is_continuing;
	static bool is_training;
	static void ReloadLocation(int player, int location, int flag, std::vector<unsigned char>& queryBuffer);

public:
	static bool StartPlay();
	static bool StartTraining(const TrainingConfig& config);
	static void StopPlay(bool is_exiting = false);
	static void SetResponse(unsigned char* resp, unsigned int len);
	static void SinglePlayThread();
	static void TrainingThread();
	static bool SinglePlayAnalyze(unsigned char* msg, unsigned int len);
	
	static void SinglePlayRefresh(int flag = 0xf81fff);
	static void SingleRefreshLocation(int player, int location, int flag);
	static void SinglePlayRefreshHand(int player, int flag = 0x781fff);
	static void SinglePlayRefreshGrave(int player, int flag = 0x181fff);
	static void SinglePlayRefreshDeck(int player, int flag = 0x181fff);
	static void SinglePlayRefreshExtra(int player, int flag = 0x181fff);
	static void SinglePlayRefreshSingle(int player, int location, int sequence, int flag = 0xf81fff);
	static void SinglePlayReload();

	static uint32_t MessageHandler(intptr_t fduel, uint32_t type);

protected:
	static Replay last_replay;
	static size_t last_replay_response_size;
	static TrainingConfig training_config;
};

}

#endif //SINGLE_MODE_H

#include <algorithm>
#include <ctime>
#include "config.h"
#include "replay.h"
#include "file_system.h"
#include "deck_manager.h"

#define LZMA_API_STATIC
#include <lzma.h>

namespace ygo {

Replay::Replay() {
	replay_data = new unsigned char[MAX_REPLAY_SIZE];
	comp_data = new unsigned char[MAX_COMP_SIZE];
}
Replay::~Replay() {
	delete[] replay_data;
	delete[] comp_data;
}
void Replay::BeginRecord() {
	if(!FileSystem::IsDirExists(L"./replay") && !FileSystem::MakeDir(L"./replay"))
		return;
	if(is_recording)
		std::fclose(fp);
	fp = myfopen("./replay/_LastReplay.yrp", "wb");
	if(!fp)
		return;
	Reset();
	is_recording = true;
}
void Replay::WriteHeader(ExtendedReplayHeader& header) {
	pheader = header;
	std::fwrite(&header, sizeof header, 1, fp);
	std::fflush(fp);
}
void Replay::WriteData(const void* data, size_t length, bool flush) {
	if(!is_recording)
		return;
	if (length > MAX_REPLAY_SIZE - replay_size)
		return;
	std::memcpy(replay_data + replay_size, data, length);
	replay_size += length;
	std::fwrite(data, length, 1, fp);
	if(flush)
		std::fflush(fp);
}
void Replay::WriteInt32(int32_t data, bool flush) {
	Write<int32_t>(data, flush);
}
size_t Replay::WriteResponse(const void* data, size_t length) {
	if(!is_recording || !data)
		return 0;
	const size_t response_length = std::min<size_t>(length, UINT8_MAX);
	if(!response_length)
		return 0;
	const size_t total_length = sizeof(uint8_t) + response_length;
	if(total_length > MAX_REPLAY_SIZE - replay_size)
		return 0;
	Write<uint8_t>(static_cast<uint8_t>(response_length), false);
	WriteData(data, response_length);
	return total_length;
}
bool Replay::RemoveData(size_t length) {
	if(!is_recording)
		return false;
	if(length > replay_size)
		return false;
	replay_size -= length;
	if(fp) {
		std::fflush(fp);
		std::fseek(fp, -static_cast<long>(length), SEEK_CUR);
	}
	return true;
}
void Replay::Flush() {
	if(!is_recording)
		return;
	std::fflush(fp);
}
bool Replay::EndRecord() {
	if(!is_recording)
		return false;
	std::fclose(fp);
	pheader.base.datasize = replay_size;
	pheader.base.flag |= REPLAY_COMPRESSED;
	lzma_options_lzma opt;
	lzma_lzma_preset(&opt, 5);
	opt.dict_size = 0x1U << 24;
	opt.lc = 3;
	opt.lp = 0;
	opt.pb = 2;
	opt.nice_len = 32;
	opt.mf = LZMA_MF_BT4;
	opt.ext_flags = 0;
	lzma_filter filters[2];
	filters[0].id = LZMA_FILTER_LZMA1EXT;
	filters[0].options = &opt;
	filters[1].id = LZMA_VLI_UNKNOWN;
	filters[1].options = nullptr;
	lzma_properties_encode(&filters[0], pheader.base.props);
	size_t out_pos = 0;
	lzma_ret lret = lzma_raw_buffer_encode(filters, nullptr, replay_data, replay_size, comp_data, &out_pos, MAX_COMP_SIZE);
	if (lret != LZMA_OK) {
		std::memcpy(comp_data, &lret, sizeof lret);
		comp_size = sizeof lret;
	} else {
		comp_size = out_pos;
	}
	is_recording = false;
	return lret == LZMA_OK;
}
bool Replay::RecordTraining(const TrainingDuel& duel, const wchar_t* player, const wchar_t* opponent) {
	const auto& config = duel.InitialConfig();
	const std::vector<uint32_t>* decks[] = {&config.player_main, &config.player_extra,
		&config.opponent_main, &config.opponent_extra};
	size_t size = 80 + sizeof(DuelParameters) + 4 * sizeof(uint32_t) + 3 * sizeof(uint32_t);
	if(config.rules.size() > 256) return false;
	size += config.rules.size() * 11;
	for(auto deck : decks) {
		if(deck->size() > MAINC_MAX) return false;
		size += deck->size() * sizeof(uint32_t);
	}
	for(const auto& frame : duel.Frames())
		if(!frame.response.empty()) size += 1 + frame.response.size();
	if(size > MAX_REPLAY_SIZE) return false;
	BeginRecord();
	if(!is_recording) return false;
	ExtendedReplayHeader header{};
	header.base.id = REPLAY_ID_YRP2;
	header.base.version = PRO_VERSION;
	header.base.flag = REPLAY_UNIFORM | REPLAY_TRAINING;
	header.base.start_time = static_cast<uint32_t>(std::time(nullptr));
	header.base.props[7] = static_cast<uint8_t>(ShuffleVersion::None);
	std::copy(duel.Seed().begin(), duel.Seed().end(), header.seed_sequence);
	WriteHeader(header);
	for(auto name : {player, opponent}) {
		uint16_t text[20]{};
		BufferIO::CopyCharArray(name, text);
		WriteData(text, sizeof text, false);
	}
	WriteInt32(config.start_lp > 0 ? config.start_lp : 8000, false);
	WriteInt32(config.start_hand >= 0 ? config.start_hand : 5, false);
	WriteInt32(config.draw_count > 0 ? config.draw_count : 1, false);
	Write<uint32_t>(DUEL_SIMPLE_AI | config.policy, false);
	for(auto deck : decks) {
		Write<uint32_t>(static_cast<uint32_t>(deck->size()), false);
		for(auto it = deck->rbegin(); it != deck->rend(); ++it) Write<uint32_t>(*it, false);
	}
	Write<uint32_t>(1, false); // Training metadata format version.
	WriteInt32(config.opponent_start_hand >= 0 ? config.opponent_start_hand
		: (config.start_hand >= 0 ? config.start_hand : 5), false);
	Write<uint32_t>(static_cast<uint32_t>(config.rules.size()), false);
	for(const auto& rule : config.rules) {
		Write<uint32_t>(rule.card, false);
		Write<uint32_t>(rule.target, false);
		Write<uint8_t>(rule.behavior, false);
		Write<uint8_t>(rule.copy, false);
		Write<uint8_t>(rule.effect, false);
	}
	// Undo already truncates this history, including automatic placement responses.
	for(const auto& frame : duel.Frames())
		if(!frame.response.empty()) WriteResponse(frame.response.data(), frame.response.size());
	return EndRecord();
}
intptr_t Replay::CreateTrainingDuel() const {
	if(!(pheader.base.flag & REPLAY_TRAINING)) return 0;
	std::array<uint32_t, SEED_COUNT> seed{};
	std::copy(std::begin(pheader.seed_sequence), std::end(pheader.seed_sequence), seed.begin());
	return TrainingDuel::CreateCore(training_config, seed);
}
bool Replay::SaveReplay(const wchar_t* base_name) {
	if(!FileSystem::IsDirExists(L"./replay") && !FileSystem::MakeDir(L"./replay"))
		return false;
	wchar_t filename[256]{};
	wchar_t path[256]{};
	BufferIO::CopyWideString(base_name, filename);
	FileSystem::SafeFileName(filename);
	if (myswprintf(path, L"./replay/%ls.yrp", filename) <= 0)
		return false;
	FILE* rfp = mywfopen(path, "wb");
	if(!rfp)
		return false;
	std::fwrite(&pheader, sizeof pheader, 1, rfp);
	std::fwrite(comp_data, comp_size, 1, rfp);
	std::fclose(rfp);
	return true;
}
bool Replay::OpenReplay(const wchar_t* name) {
	FILE* rfp = mywfopen(name, "rb");
	if(!rfp) {
		wchar_t fname[256];
		if (myswprintf(fname, L"./replay/%ls", name) <= 0)
			return false;
		rfp = mywfopen(fname, "rb");
	}
	if(!rfp)
		return false;

	Reset();
	bool correct_header = true;
	if (std::fread(&pheader, sizeof pheader.base, 1, rfp) < 1)
		correct_header = false;
	else if (pheader.base.id != REPLAY_ID_YRP1 && pheader.base.id != REPLAY_ID_YRP2)
		correct_header = false;
	else if (pheader.base.version < 0x12d0u)
		correct_header = false;
	else if (pheader.base.version >= 0x1353u && !(pheader.base.flag & REPLAY_UNIFORM))
		correct_header = false;
	if (!correct_header) {
		std::fclose(rfp);
		return false;
	}
	if (pheader.base.id == REPLAY_ID_YRP2 && std::fread(reinterpret_cast<unsigned char*>(&pheader) + sizeof pheader.base, sizeof pheader - sizeof pheader.base, 1, rfp) < 1) {
		std::fclose(rfp);
		return false;
	}
	if(pheader.base.flag & REPLAY_COMPRESSED) {
		comp_size = std::fread(comp_data, 1, MAX_COMP_SIZE, rfp);
		std::fclose(rfp);
		if (pheader.base.datasize > MAX_REPLAY_SIZE)
			return false;
		replay_size = pheader.base.datasize;
		lzma_filter filter;
		filter.id = LZMA_FILTER_LZMA1;
		filter.options = nullptr;
		if (lzma_properties_decode(&filter, nullptr, pheader.base.props, SIZE_LZMA1_PROPS) != LZMA_OK)
			return false;
		lzma_options_lzma *lzma_opt = static_cast<lzma_options_lzma *>(filter.options);
		lzma_set_ext_size(*lzma_opt, replay_size);
		lzma_opt->ext_flags = LZMA_LZMA1EXT_ALLOW_EOPM;
		filter.id = LZMA_FILTER_LZMA1EXT;
		lzma_filter filters[2] = { filter, { LZMA_VLI_UNKNOWN, nullptr } };
		size_t in_pos = 0, out_pos = 0;
		lzma_ret lret = lzma_raw_buffer_decode(filters, nullptr, comp_data, &in_pos, comp_size, replay_data, &out_pos, replay_size);
		lzma_filters_free(filters, nullptr);
		if (lret != LZMA_OK || out_pos != replay_size) {
			replay_size = 0;
			return false;
		}
	} else {
		replay_size = std::fread(replay_data, 1, MAX_REPLAY_SIZE, rfp);
		std::fclose(rfp);
		comp_size = 0;
	}
	is_replaying = true;
	can_read = true;
	if (!ReadInfo()) {
		Reset();
		return false;
	}
	info_offset = data_position;
	data_position = 0;
	return true;
}
bool Replay::DeleteReplay(const wchar_t* name) {
	if (std::wcschr(name, L'/') || std::wcschr(name, L'\\'))
		return false;
	wchar_t fname[256];
	if(myswprintf(fname, L"./replay/%ls", name) <= 0)
		return false;
	return FileSystem::RemoveFile(fname);
}
bool Replay::RenameReplay(const wchar_t* oldname, const wchar_t* newname) {
	wchar_t old_path[256];
	wchar_t new_path[256];
	if (std::wcschr(oldname, L'/') || std::wcschr(oldname, L'\\'))
		return false;
	if (std::wcschr(newname, L'/') || std::wcschr(newname, L'\\'))
		return false;
	if (myswprintf(old_path, L"./replay/%ls", oldname) <= 0)
		return false;
	if (myswprintf(new_path, L"./replay/%ls", newname) <= 0)
		return false;
	return FileSystem::Rename(old_path, new_path);
}
bool Replay::ReadNextResponse(unsigned char resp[]) {
	uint8_t len{};
	if (!ReadData(&len, sizeof len))
		return false;
	if (!ReadData(resp, len))
		return false;
	return true;
}
bool Replay::ReadName(wchar_t* data) {
	uint16_t buffer[20]{};
	if (!ReadData(buffer, sizeof buffer)) {
		return false;
	}
	BufferIO::CopyWStr(buffer, data, 20);
	return true;
}
void Replay::ReadHeader(ExtendedReplayHeader& header) {
	header = pheader;
}
bool Replay::ReadData(void* data, size_t length) {
	if (!is_replaying || !can_read)
		return false;
	if (length > replay_size - data_position) {
		can_read = false;
		return false;
	}
	if (length)
		std::memcpy(data, replay_data + data_position, length);
	data_position += length;
	return true;
}
int32_t Replay::ReadInt32() {
	return Read<int32_t>();
}
void Replay::Rewind() {
	data_position = 0;
	can_read = true;
}
void Replay::Reset() {
	is_recording = false;
	is_replaying = false;
	can_read = false;
	replay_size = 0;
	comp_size = 0;
	data_position = 0;
	info_offset = 0;
	players.clear();
	params = { 0 };
	training_config = TrainingConfig{};
	decks.clear();
	script_name.clear();
}
void Replay::SkipInfo(){
	if (data_position == 0)
		data_position += info_offset;
}
bool Replay::IsReplaying() const {
	return is_replaying;
}
bool Replay::ReadInfo() {
	int player_count = (pheader.base.flag & REPLAY_TAG) ? 4 : 2;
	for (int i = 0; i < player_count; ++i) {
		wchar_t name[20]{};
		if (!ReadName(name))
			return false;
		players.push_back(name);
	}
	if (!ReadData(&params, sizeof params))
		return false;
	if((pheader.base.flag & REPLAY_TRAINING)
		&& (pheader.base.id != REPLAY_ID_YRP2 || (pheader.base.flag & (REPLAY_TAG | REPLAY_SINGLE_MODE))))
		return false;
	bool is_tag1 = pheader.base.flag & REPLAY_TAG;
	bool is_tag2 = params.duel_flag & DUEL_TAG_MODE;
	if (is_tag1 != is_tag2)
		return false;
	if (pheader.base.flag & REPLAY_SINGLE_MODE) {
		uint16_t slen = Read<uint16_t>();
		char filename[256]{};
		if (slen == 0 || slen > sizeof(filename) - 1)
			return false;
		if (!ReadData(filename, slen))
			return false;
		filename[slen] = 0;
		if (std::strncmp(filename, "./single/", 9))
			return false;
		script_name = filename + 9;
		if (script_name.find_first_of(R"(/\)") != std::string::npos)
			return false;
	}
	else {
		for (int p = 0; p < player_count; ++p) {
			DeckArray deck;
			uint32_t main = Read<uint32_t>();
			if (main > MAINC_MAX)
				return false;
			if (main)
				deck.main.resize(main);
			if (!ReadData(deck.main.data(), main * sizeof(uint32_t)))
				return false;
			uint32_t extra = Read<uint32_t>();
			if (extra > MAINC_MAX)
				return false;
			if (extra)
				deck.extra.resize(extra);
			if (!ReadData(deck.extra.data(), extra * sizeof(uint32_t)))
				return false;
			decks.push_back(deck);
		}
	}
	if(pheader.base.flag & REPLAY_TRAINING) {
		uint32_t version = 0, count = 0;
		if(!ReadData(&version, sizeof version) || version != 1
			|| !ReadData(&training_config.opponent_start_hand, sizeof(int32_t))
			|| training_config.opponent_start_hand < 0 || training_config.opponent_start_hand > 60
			|| !ReadData(&count, sizeof count) || count > 256)
			return false;
		training_config.start_lp = params.start_lp;
		training_config.start_hand = params.start_hand;
		training_config.draw_count = params.draw_count;
		training_config.policy = params.duel_flag & ~DUEL_SIMPLE_AI;
		training_config.player_main.assign(decks[0].main.rbegin(), decks[0].main.rend());
		training_config.player_extra.assign(decks[0].extra.rbegin(), decks[0].extra.rend());
		training_config.opponent_main.assign(decks[1].main.rbegin(), decks[1].main.rend());
		training_config.opponent_extra.assign(decks[1].extra.rbegin(), decks[1].extra.rend());
		for(uint32_t i = 0; i < count; ++i) {
			training_rule rule{};
			if(!ReadData(&rule.card, sizeof rule.card) || !ReadData(&rule.target, sizeof rule.target)
				|| !ReadData(&rule.behavior, sizeof rule.behavior) || !ReadData(&rule.copy, sizeof rule.copy)
				|| !ReadData(&rule.effect, sizeof rule.effect) || rule.behavior > TRAINING_BEHAVIOR_EFFECT)
				return false;
			training_config.rules.push_back(rule);
		}
	}
	return true;
}

}

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#if !defined(GEKKO) && !defined(WIIU) && !defined(DS)
#include <fstream>
#include <iostream>
#endif
#include <limits>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef GEKKO
#include <fat.h>
#include <gccore.h>
#include <ogc/console.h>
#include <wiikeyboard/keyboard.h>
#include <wiikeyboard/usbkeyboard.h>
#include <wiiuse/wpad.h>
#elif defined(WIIU)
#include <coreinit/memdefaultheap.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <vpad/input.h>
#include <whb/proc.h>
#elif defined(DS)
#include <nds.h>
#include "rom_assets.h"
#endif

#if defined(GEKKO) || defined(WIIU) || defined(DS)
#include <cstdarg>
#endif

#ifdef WIIU
#define WPAD_BUTTON_BACK VPAD_BUTTON_ZL
#define WPAD_BUTTON_UP VPAD_BUTTON_UP
#define WPAD_BUTTON_DOWN VPAD_BUTTON_DOWN
#define WPAD_BUTTON_LEFT VPAD_BUTTON_LEFT
#define WPAD_BUTTON_RIGHT VPAD_BUTTON_RIGHT
#define WPAD_BUTTON_A VPAD_BUTTON_A
#define WPAD_BUTTON_B VPAD_BUTTON_B
#define WPAD_BUTTON_1 VPAD_BUTTON_L
#define WPAD_BUTTON_2 VPAD_BUTTON_R
#define WPAD_BUTTON_MINUS VPAD_BUTTON_MINUS
#define WPAD_BUTTON_PLUS VPAD_BUTTON_PLUS
#endif

#ifdef DS
#define WPAD_BUTTON_BACK KEY_L
#define WPAD_BUTTON_UP KEY_UP
#define WPAD_BUTTON_DOWN KEY_DOWN
#define WPAD_BUTTON_LEFT KEY_LEFT
#define WPAD_BUTTON_RIGHT KEY_RIGHT
#define WPAD_BUTTON_A KEY_A
#define WPAD_BUTTON_B KEY_B
#define WPAD_BUTTON_1 KEY_X
#define WPAD_BUTTON_2 KEY_Y
#define WPAD_BUTTON_MINUS KEY_SELECT
#define WPAD_BUTTON_PLUS KEY_R
#endif

namespace {

#if defined(GEKKO) || defined(WIIU) || defined(DS)
void app_clear();
void app_printf(const char* format, ...);
void app_scan();
int app_buttons_down();
void app_wait();
bool app_running();
bool app_usb_keyboard_connected();
void app_platform_shutdown();
bool app_take_touch(int& row, int& column);
#if defined(WIIU) || defined(DS)
void app_platform_init();
void app_mark_touch_keyboard();
#endif
#endif

struct Tensor {
    uint8_t type;
    std::vector<uint32_t> shape;
    float scale;
    const uint8_t* data;
    size_t byte_count;

    size_t elements() const {
        size_t count = 1;
        for (size_t i = 0; i < shape.size(); ++i) count *= shape[i];
        return count;
    }

    float at(size_t index) const {
        if (type == 1) {
            uint32_t bits = (static_cast<uint32_t>(data[index * 4]) << 24) |
                            (static_cast<uint32_t>(data[index * 4 + 1]) << 16) |
                            (static_cast<uint32_t>(data[index * 4 + 2]) << 8) |
                            static_cast<uint32_t>(data[index * 4 + 3]);
            float value;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        }
        return static_cast<int8_t>(data[index]) * scale;
    }
};

struct MergeRule {
    uint32_t rank;
    uint16_t result;
};

class BinaryReader {
public:
    explicit BinaryReader(const char* path)
        : file_(std::fopen(path, "rb")), data_(nullptr), size_(0), position_(0) {
        if (!file_) throw std::runtime_error(std::string("Cannot open ") + path);
    }

    BinaryReader(const uint8_t* data, size_t size)
        : file_(nullptr), data_(data), size_(size), position_(0) {}

    ~BinaryReader() {
        if (file_) std::fclose(file_);
    }

    bool read(void* output, size_t size) {
        if (file_) return std::fread(output, 1, size, file_) == size;
        if (size > size_ - position_) return false;
        std::memcpy(output, data_ + position_, size);
        position_ += size;
        return true;
    }

    bool read_view(const uint8_t*& output, size_t size) {
        if (file_ || size > size_ - position_) return false;
        output = data_ + position_;
        position_ += size;
        return true;
    }

    bool read_u8(uint8_t& value) { return read(&value, 1); }

    bool read_u16(uint16_t& value) {
        uint8_t b[2];
        if (!read(b, sizeof(b))) return false;
        value = (static_cast<uint16_t>(b[0]) << 8) | b[1];
        return true;
    }

    bool read_u32(uint32_t& value) {
        uint8_t b[4];
        if (!read(b, sizeof(b))) return false;
        value = (static_cast<uint32_t>(b[0]) << 24) |
                (static_cast<uint32_t>(b[1]) << 16) |
                (static_cast<uint32_t>(b[2]) << 8) | b[3];
        return true;
    }

    bool read_f32(float& value) {
        uint32_t bits;
        if (!read_u32(bits)) return false;
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }

private:
    FILE* file_;
    const uint8_t* data_;
    size_t size_;
    size_t position_;
};

#ifdef DS
void read_cartridge_asset(uint32_t offset, uint8_t* output, size_t size) {
    const uint32_t flags =
        CARD_DELAY1(0x1FFF) | CARD_DELAY2(0x3F) | CARD_CLK_SLOW |
        CARD_WR | CARD_nRESET | CARD_SEC_CMD | CARD_SEC_DAT |
        CARD_ACTIVATE | CARD_BLK_SIZE(1);
    uint32_t scratch[0x200 / sizeof(uint32_t)];
    while (size > 0) {
        const size_t chunk = std::min<size_t>(size, 0x200);
        uint32_t* destination = chunk == 0x200
            ? reinterpret_cast<uint32_t*>(output)
            : scratch;
        cardParamCommand(CARD_CMD_DATA_READ, offset, flags, destination,
                         sizeof(scratch) / sizeof(scratch[0]));
        if (chunk < 0x200) {
            std::memcpy(output, scratch, chunk);
        }
        offset += static_cast<uint32_t>(chunk);
        output += chunk;
        size -= chunk;
    }
}
#endif

struct Tokenizer {
    std::vector<std::string> tokens;
    std::unordered_map<uint32_t, MergeRule> merges;
    std::vector<uint8_t> special;
    std::vector<uint32_t> special_ids;
    bool digit_aware;
    int eos_id;
    int byte_ids[256];

    static uint32_t pair_key(uint16_t left, uint16_t right) {
        return (static_cast<uint32_t>(left) << 16) | right;
    }

    void load(const char* path) {
        BinaryReader reader(path);
        load(reader);
    }

    void load(const uint8_t* data, size_t size) {
        BinaryReader reader(data, size);
        load(reader);
    }

#ifdef DS
    void load_cartridge(uint32_t offset, uint32_t size) {
        std::vector<uint8_t> bytes(size);
        read_cartridge_asset(offset, &bytes[0], bytes.size());
        load(&bytes[0], bytes.size());
    }
#endif

    void load(BinaryReader& reader) {
        char magic[4];
        uint32_t vocab_size, merge_count;
        if (!reader.read(magic, sizeof(magic)) ||
            (std::memcmp(magic, "TKB1", 4) != 0 &&
             std::memcmp(magic, "TKB2", 4) != 0 &&
             std::memcmp(magic, "TKB3", 4) != 0) ||
            !reader.read_u32(vocab_size) || !reader.read_u32(merge_count)) {
            throw std::runtime_error("Invalid tokenizer header");
        }
        const bool has_special_metadata = std::memcmp(magic, "TKB1", 4) != 0;
        const bool has_tokenizer_flags = std::memcmp(magic, "TKB3", 4) == 0;
        digit_aware = std::memcmp(magic, "TKB2", 4) == 0;
        uint32_t special_count = 0;
        if (has_special_metadata) {
            uint32_t eos, flags = 0;
            if (!reader.read_u32(special_count) || !reader.read_u32(eos) ||
                (has_tokenizer_flags && !reader.read_u32(flags))) {
                throw std::runtime_error("Truncated tokenizer metadata");
            }
            eos_id = static_cast<int>(eos);
            if (has_tokenizer_flags) digit_aware = (flags & 1) != 0;
        } else {
            eos_id = 0;
        }
        tokens.resize(vocab_size);
        special.assign(vocab_size, 0);
        for (uint32_t i = 0; i < vocab_size; ++i) {
            uint16_t length;
            uint8_t is_special = 0;
            if ((has_special_metadata && !reader.read_u8(is_special)) ||
                !reader.read_u16(length)) {
                throw std::runtime_error("Truncated tokenizer vocabulary");
            }
            special[i] = is_special;
            if (is_special) special_ids.push_back(i);
            tokens[i].resize(length);
            if (length && !reader.read(&tokens[i][0], length)) {
                throw std::runtime_error("Truncated tokenizer token");
            }
        }
        for (uint32_t rank = 0; rank < merge_count; ++rank) {
            uint16_t left, right, result;
            if (!reader.read_u16(left) || !reader.read_u16(right) ||
                !reader.read_u16(result)) {
                throw std::runtime_error("Truncated tokenizer merges");
            }
            merges[pair_key(left, right)] = MergeRule{rank, result};
        }
        if (special_count > vocab_size) {
            throw std::runtime_error("Invalid special-token count");
        }

        for (int i = 0; i < 256; ++i) byte_ids[i] = -1;
        for (uint32_t id = 0; id < tokens.size(); ++id) {
            if (!special[id] && tokens[id].size() == 1) {
                byte_ids[static_cast<uint8_t>(tokens[id][0])] = static_cast<int>(id);
            }
        }
        for (int i = 0; i < 256; ++i) {
            if (byte_ids[i] < 0) byte_ids[i] = eos_id;
        }
    }

    static bool is_space(unsigned char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
    }

    static int char_class(unsigned char c) {
        if (is_space(c)) return 0;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c >= 0x80) return 1;
        if (c >= '0' && c <= '9') return 2;
        return 3;
    }

    static size_t utf8_char_width(unsigned char c) {
        if ((c & 0x80) == 0) return 1;
        if ((c & 0xE0) == 0xC0) return 2;
        if ((c & 0xF0) == 0xE0) return 3;
        if ((c & 0xF8) == 0xF0) return 4;
        return 1;
    }

    bool contraction(const std::string& text, size_t pos, size_t& length) const {
        static const char* suffixes[] = {"'s", "'t", "'re", "'ve", "'m", "'ll", "'d"};
        for (size_t i = 0; i < sizeof(suffixes) / sizeof(suffixes[0]); ++i) {
            size_t n = std::strlen(suffixes[i]);
            if (pos + n > text.size()) continue;
            bool match = true;
            for (size_t j = 0; j < n; ++j) {
                char a = text[pos + j];
                char b = suffixes[i][j];
                if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
                if (a != b) match = false;
            }
            if (match) {
                length = n;
                return true;
            }
        }
        return false;
    }

    void encode_piece(const std::string& piece, std::vector<int>& output) const {
        std::vector<uint16_t> ids;
        ids.reserve(piece.size());
        for (size_t i = 0; i < piece.size(); ++i) {
            const int byte_id = byte_ids[static_cast<uint8_t>(piece[i])];
            ids.push_back(byte_id >= 0
                              ? static_cast<uint16_t>(byte_id)
                              : static_cast<uint16_t>(eos_id));
        }
        while (ids.size() > 1) {
            uint32_t best_rank = std::numeric_limits<uint32_t>::max();
            size_t best_at = ids.size();
            uint16_t best_result = 0;
            for (size_t i = 0; i + 1 < ids.size(); ++i) {
                std::unordered_map<uint32_t, MergeRule>::const_iterator rule =
                    merges.find(pair_key(ids[i], ids[i + 1]));
                if (rule != merges.end() && rule->second.rank < best_rank) {
                    best_rank = rule->second.rank;
                    best_at = i;
                    best_result = rule->second.result;
                }
            }
            if (best_at == ids.size()) break;
            ids[best_at] = best_result;
            ids.erase(ids.begin() + best_at + 1);
        }
        for (size_t i = 0; i < ids.size(); ++i) output.push_back(ids[i]);
    }

    std::vector<int> encode(const std::string& text) const {
        std::vector<int> output;
        size_t pos = 0;
        while (pos < text.size()) {
            size_t special_at = text.size();
            uint32_t special_id = 0;
            if (!special_ids.empty()) {
                for (size_t s = 0; s < special_ids.size(); ++s) {
                    const uint32_t id = special_ids[s];
                    if (!tokens[id].empty() &&
                        pos + tokens[id].size() <= text.size() &&
                        text.compare(pos, tokens[id].size(), tokens[id]) == 0 &&
                        tokens[id].size() < special_at - pos) {
                        special_at = pos + tokens[id].size();
                        special_id = id;
                    }
                }
            }
            if (special_at != text.size()) {
                output.push_back(static_cast<int>(special_id));
                pos = special_at;
                continue;
            }
            size_t start = pos;
            if (text[pos] == '\'') {
                size_t length = 0;
                if (contraction(text, pos, length)) {
                    encode_piece(text.substr(pos, length), output);
                    pos += length;
                    continue;
                }
            }

            if (is_space(static_cast<unsigned char>(text[pos]))) {
                size_t run_end = pos;
                while (run_end < text.size() && is_space(static_cast<unsigned char>(text[run_end]))) {
                    ++run_end;
                }
                if (run_end == text.size()) {
                    encode_piece(text.substr(pos), output);
                    break;
                }
                if (run_end - pos > 1) {
                    encode_piece(text.substr(pos, run_end - pos - 1), output);
                    pos = run_end - 1;
                }
                start = pos++;
                if (pos == text.size()) {
                    encode_piece(text.substr(start), output);
                    break;
                }
            }

            if (digit_aware && start < pos) {
                bool matched_special = false;
                for (size_t s = 0; s < special_ids.size(); ++s) {
                    const uint32_t id = special_ids[s];
                    if (pos + tokens[id].size() <= text.size() &&
                        text.compare(pos, tokens[id].size(), tokens[id]) == 0) {
                        encode_piece(text.substr(start, pos - start), output);
                        output.push_back(static_cast<int>(id));
                        pos += tokens[id].size();
                        matched_special = true;
                        break;
                    }
                }
                if (matched_special) continue;
            }

            int kind = char_class(static_cast<unsigned char>(text[pos]));
            if (kind == 0) {
                encode_piece(text.substr(pos, 1), output);
                ++pos;
                continue;
            }
            size_t end = pos;
            while (end < text.size() &&
                   char_class(static_cast<unsigned char>(text[end])) == kind) {
                if (digit_aware && kind == 2) break;
                size_t width = utf8_char_width(static_cast<unsigned char>(text[end]));
                end += std::min(width, text.size() - end);
            }
            if (end == pos) ++end;
            encode_piece(text.substr(start, end - start), output);
            pos = end;
        }
        return output;
    }

    std::string decode(const std::vector<int>& ids) const {
        std::string result;
        for (size_t i = 0; i < ids.size(); ++i) {
            if (ids[i] >= 0 && static_cast<size_t>(ids[i]) < tokens.size()) {
                if (!special[ids[i]]) result += tokens[ids[i]];
            }
        }
        return result;
    }

};

struct Model {
    uint32_t architecture;
    uint32_t layers;
    uint32_t vocab_size;
    uint32_t context;
    uint32_t hidden;
    uint32_t heads;
    uint32_t kv_heads;
    uint32_t intermediate;
    uint32_t head_dim;
    float rope_theta;
    float rms_eps;
    float embedding_scale;
    int eos_id;
    std::unordered_map<std::string, Tensor> tensors;

    std::vector<uint8_t> owned_bytes;

#if !defined(GEKKO) && !defined(WIIU) && !defined(DS)
    void load(const char* path) {
        std::ifstream input(path, std::ios::binary | std::ios::ate);
        if (!input) throw std::runtime_error(std::string("Cannot open ") + path);
        const std::streamsize size = input.tellg();
        if (size <= 0) throw std::runtime_error("Weights file is empty");
        input.seekg(0, std::ios::beg);
        owned_bytes.resize(static_cast<size_t>(size));
        if (!input.read(reinterpret_cast<char*>(&owned_bytes[0]), size)) {
            throw std::runtime_error("Could not read weights file");
        }
        load(&owned_bytes[0], owned_bytes.size());
    }
#endif

    void load_file(const char* path) {
        FILE* file = std::fopen(path, "rb");
        if (!file) throw std::runtime_error(std::string("Cannot open ") + path);
        if (std::fseek(file, 0, SEEK_END) != 0) {
            std::fclose(file);
            throw std::runtime_error(std::string("Cannot seek ") + path);
        }
        const long file_size = std::ftell(file);
        if (file_size <= 0 || std::fseek(file, 0, SEEK_SET) != 0) {
            std::fclose(file);
            throw std::runtime_error(std::string("Invalid model file: ") + path);
        }
        owned_bytes.resize(static_cast<size_t>(file_size));
        const size_t bytes_read = std::fread(&owned_bytes[0], 1, owned_bytes.size(), file);
        std::fclose(file);
        if (bytes_read != owned_bytes.size()) {
            throw std::runtime_error(std::string("Could not read model file: ") + path);
        }
        load(&owned_bytes[0], owned_bytes.size());
    }

#ifdef DS
    void load_cartridge(uint32_t offset, uint32_t size) {
        if (size == 0) throw std::runtime_error("Weights file is empty");
        owned_bytes.resize(size);
        read_cartridge_asset(offset, &owned_bytes[0], owned_bytes.size());
        load(&owned_bytes[0], owned_bytes.size());
    }
#endif

    void load(const uint8_t* data, size_t size) {
        BinaryReader reader(data, size);
        tensors.clear();
        char magic[4];
        uint32_t version, tensor_count;
        if (!reader.read(magic, sizeof(magic))) {
            throw std::runtime_error("Invalid weights header");
        }
        if (std::memcmp(magic, "SWM1", 4) == 0) {
            architecture = 1;
            if (!reader.read_u32(version) || (version != 1 && version != 2) ||
                !reader.read_u32(layers) || !reader.read_u32(vocab_size) ||
                !reader.read_u32(context) || !reader.read_u32(hidden) ||
                !reader.read_u32(heads) || !reader.read_u32(tensor_count)) {
                throw std::runtime_error("Invalid story weights header");
            }
            kv_heads = heads;
            intermediate = hidden * 4;
            head_dim = hidden / heads;
            rope_theta = 0.0f;
            rms_eps = 1e-5f;
            embedding_scale = 1.0f;
            eos_id = 0;
        } else if (std::memcmp(magic, "BNM1", 4) == 0) {
            uint32_t bos_id, eos_id_value;
            if (!reader.read_u32(version) ||
                (version != 1 && version != 2 && version != 3 &&
                 version != 4 && version != 5) ||
                !reader.read_u32(layers) || !reader.read_u32(vocab_size) ||
                !reader.read_u32(context) || !reader.read_u32(hidden) ||
                !reader.read_u32(heads) || !reader.read_u32(kv_heads) ||
                !reader.read_u32(intermediate) || !reader.read_u32(head_dim) ||
                !reader.read_f32(rope_theta) || !reader.read_f32(rms_eps) ||
                !reader.read_u32(bos_id) || !reader.read_u32(eos_id_value) ||
                !reader.read_u32(tensor_count)) {
                throw std::runtime_error("Invalid BananaMind weights header");
            }
            architecture = version == 5 ? 6 : version == 4 ? 5 :
                           version == 3 ? 4 : version == 2 ? 3 : 2;
            eos_id = static_cast<int>(eos_id_value);
            embedding_scale = version >= 3 ? 1.0f
                                            : std::sqrt(static_cast<float>(hidden));
        } else {
            throw std::runtime_error("Unknown weights file format");
        }

        for (uint32_t i = 0; i < tensor_count; ++i) {
            uint16_t name_length;
            uint8_t type, rank;
            if (!reader.read_u16(name_length) ||
                !reader.read_u8(type) || !reader.read_u8(rank)) {
                throw std::runtime_error("Truncated tensor record");
            }
            std::string name(name_length, '\0');
            if (name_length && !reader.read(&name[0], name_length)) {
                throw std::runtime_error("Truncated tensor name");
            }
            Tensor tensor;
            tensor.type = type;
            for (uint8_t d = 0; d < rank; ++d) {
                uint32_t dimension;
                if (!reader.read_u32(dimension)) {
                    throw std::runtime_error("Truncated tensor shape");
                }
                tensor.shape.push_back(dimension);
            }
            uint32_t payload_size;
            if (!reader.read_f32(tensor.scale) || !reader.read_u32(payload_size)) {
                throw std::runtime_error("Truncated tensor metadata");
            }
            if (type != 1 && type != 2) throw std::runtime_error("Unknown tensor type");
            size_t element_count = 1;
            for (size_t d = 0; d < tensor.shape.size(); ++d) {
                if (tensor.shape[d] &&
                    element_count > std::numeric_limits<size_t>::max() / tensor.shape[d]) {
                    throw std::runtime_error("Tensor shape overflow");
                }
                element_count *= tensor.shape[d];
            }
            const size_t expected_size = element_count * (type == 1 ? 4 : 1);
            if (payload_size != expected_size) {
                throw std::runtime_error("Tensor payload size does not match shape");
            }
            if (!reader.read_view(tensor.data, payload_size)) {
                throw std::runtime_error("Truncated tensor payload");
            }
            tensor.byte_count = payload_size;
            tensors[name] = tensor;
        }
        if (tensors.size() != tensor_count) throw std::runtime_error("Duplicate tensor name");
        require("transformer.wte.weight");
        if (architecture == 1) {
            require("transformer.wpe.weight");
        } else {
            require("transformer.ln_f.weight");
        }
    }

    const Tensor& get(const std::string& name) const {
        std::unordered_map<std::string, Tensor>::const_iterator it = tensors.find(name);
        if (it == tensors.end()) throw std::runtime_error("Missing tensor: " + name);
        return it->second;
    }

    void require(const std::string& name) const { (void)get(name); }

private:
};

void layer_norm(const std::vector<float>& input, std::vector<float>& output,
                const Tensor& weight, const Tensor& bias) {
    const size_t n = input.size();
    double mean = 0.0;
    for (size_t i = 0; i < n; ++i) mean += input[i];
    mean /= n;
    double variance = 0.0;
    for (size_t i = 0; i < n; ++i) {
        double d = input[i] - mean;
        variance += d * d;
    }
    variance /= n;
    const float inv = 1.0f / std::sqrt(static_cast<float>(variance) + 1e-5f);
    output.resize(n);
    for (size_t i = 0; i < n; ++i) {
        output[i] = (input[i] - static_cast<float>(mean)) * inv * weight.at(i) + bias.at(i);
    }
}

void linear(const Tensor& weight, const Tensor& bias,
            const std::vector<float>& input, std::vector<float>& output) {
    const size_t in = weight.shape[0];
    const size_t out = weight.shape[1];
    if (input.size() != in || bias.elements() != out) {
        throw std::runtime_error("Linear tensor shape mismatch");
    }
    output.resize(out);
    for (size_t j = 0; j < out; ++j) output[j] = bias.at(j);
    for (size_t i = 0; i < in; ++i) {
        const float x = input[i];
        const size_t row = i * out;
        for (size_t j = 0; j < out; ++j) output[j] += x * weight.at(row + j);
    }
}

struct Cache {
    std::vector<std::vector<float> > keys;
    std::vector<std::vector<float> > values;
};

void model_step(const Model& model, Cache& cache, int token, uint32_t position,
                std::vector<float>& logits) {
    if (model.architecture == 2 || model.architecture == 3 ||
        model.architecture == 4 || model.architecture == 5 ||
        model.architecture == 6) {
        const uint32_t d_model = model.hidden;
        const uint32_t kv_width = model.kv_heads * model.head_dim;
        const Tensor& token_embedding = model.get("transformer.wte.weight");
        std::vector<float> x(d_model);
        for (uint32_t i = 0; i < d_model; ++i) {
            x[i] = token_embedding.at(static_cast<size_t>(token) * d_model + i) *
                   model.embedding_scale;
        }

        if (cache.keys.empty()) {
            cache.keys.resize(model.layers);
            cache.values.resize(model.layers);
            for (uint32_t l = 0; l < model.layers; ++l) {
                cache.keys[l].reserve(static_cast<size_t>(model.context) * kv_width);
                cache.values[l].reserve(static_cast<size_t>(model.context) * kv_width);
            }
        }

        const auto normalize = [&model](
                                   const std::vector<float>& input,
                                   const Tensor& weight,
                                   std::vector<float>& output) {
            double squares = 0.0;
            for (size_t i = 0; i < input.size(); ++i) squares += input[i] * input[i];
            const float scale = 1.0f / std::sqrt(
                static_cast<float>(squares / input.size()) + model.rms_eps);
            output.resize(input.size());
            for (size_t i = 0; i < input.size(); ++i) {
                output[i] = input[i] * scale * weight.at(i);
            }
        };
        const auto project = [](const Tensor& weight,
                                const std::vector<float>& input,
                                std::vector<float>& output) {
            const size_t in = weight.shape[0];
            const size_t out = weight.shape[1];
            if (input.size() != in) throw std::runtime_error("Projection tensor shape mismatch");
            output.assign(out, 0.0f);
            for (size_t i = 0; i < in; ++i) {
                const float value = input[i];
                const size_t row = i * out;
                for (size_t j = 0; j < out; ++j) {
                    output[j] += value * weight.at(row + j);
                }
            }
        };

        std::vector<float> rope_cos(model.head_dim / 2);
        std::vector<float> rope_sin(model.head_dim / 2);
        for (uint32_t j = 0; j < model.head_dim; j += 2) {
            const float angle = static_cast<float>(position) /
                std::pow(model.rope_theta, static_cast<float>(j) / model.head_dim);
            rope_cos[j / 2] = std::cos(angle);
            rope_sin[j / 2] = std::sin(angle);
        }

        for (uint32_t layer = 0; layer < model.layers; ++layer) {
            const std::string prefix = "transformer.h." + std::to_string(layer) + ".";
            std::vector<float> norm1;
            normalize(x, model.get(prefix + "ln_1.weight"), norm1);
            std::vector<float> q, k, v;
            project(model.get(prefix + "attn.q_proj.weight"), norm1, q);
            project(model.get(prefix + "attn.k_proj.weight"), norm1, k);
            project(model.get(prefix + "attn.v_proj.weight"), norm1, v);

            if (model.architecture == 2 || model.architecture == 5) {
            for (uint32_t h = 0; h < model.heads; ++h) {
                const size_t base = static_cast<size_t>(h) * model.head_dim;
                double squares = 0.0;
                for (uint32_t j = 0; j < model.head_dim; ++j) {
                    squares += q[base + j] * q[base + j];
                }
                const float scale = 1.0f / std::sqrt(
                    static_cast<float>(squares / model.head_dim) + model.rms_eps);
                const Tensor& q_norm = model.get(prefix + "attn.q_norm.weight");
                for (uint32_t j = 0; j < model.head_dim; ++j) {
                    q[base + j] *= scale * q_norm.at(j);
                }
            }
            for (uint32_t h = 0; h < model.kv_heads; ++h) {
                const size_t base = static_cast<size_t>(h) * model.head_dim;
                double squares = 0.0;
                for (uint32_t j = 0; j < model.head_dim; ++j) {
                    squares += k[base + j] * k[base + j];
                }
                const float scale = 1.0f / std::sqrt(
                    static_cast<float>(squares / model.head_dim) + model.rms_eps);
                const Tensor& k_norm = model.get(prefix + "attn.k_norm.weight");
                for (uint32_t j = 0; j < model.head_dim; ++j) {
                    k[base + j] *= scale * k_norm.at(j);
                }
            }
            }

            const bool split_half_rope =
                model.architecture == 4 || model.architecture == 5;
            for (uint32_t h = 0; h < model.heads; ++h) {
                const size_t base = static_cast<size_t>(h) * model.head_dim;
                for (uint32_t j = 0; j < model.head_dim / 2; ++j) {
                    const size_t first = split_half_rope ? j : 2 * j;
                    const size_t second = split_half_rope
                        ? j + model.head_dim / 2 : 2 * j + 1;
                    const float cosine = rope_cos[j];
                    const float sine = rope_sin[j];
                    const float even = q[base + first];
                    const float odd = q[base + second];
                    q[base + first] = even * cosine - odd * sine;
                    q[base + second] = even * sine + odd * cosine;
                }
            }
            for (uint32_t h = 0; h < model.kv_heads; ++h) {
                const size_t base = static_cast<size_t>(h) * model.head_dim;
                for (uint32_t j = 0; j < model.head_dim / 2; ++j) {
                    const size_t first = split_half_rope ? j : 2 * j;
                    const size_t second = split_half_rope
                        ? j + model.head_dim / 2 : 2 * j + 1;
                    const float cosine = rope_cos[j];
                    const float sine = rope_sin[j];
                    const float even = k[base + first];
                    const float odd = k[base + second];
                    k[base + first] = even * cosine - odd * sine;
                    k[base + second] = even * sine + odd * cosine;
                }
            }

            std::vector<float>& keys = cache.keys[layer];
            std::vector<float>& values = cache.values[layer];
            keys.insert(keys.end(), k.begin(), k.end());
            values.insert(values.end(), v.begin(), v.end());
            std::vector<float> attended(d_model, 0.0f);
            std::vector<float> scores(position + 1);
            const float attention_scale = 1.0f /
                std::sqrt(static_cast<float>(model.head_dim));
            const uint32_t heads_per_kv = model.heads / model.kv_heads;
            for (uint32_t h = 0; h < model.heads; ++h) {
                const uint32_t kv_head = h / heads_per_kv;
                const size_t query_base = static_cast<size_t>(h) * model.head_dim;
                const size_t kv_base = static_cast<size_t>(kv_head) * model.head_dim;
                float maximum = -std::numeric_limits<float>::infinity();
                for (uint32_t t = 0; t <= position; ++t) {
                    double dot = 0.0;
                    const size_t cache_base = static_cast<size_t>(t) * kv_width + kv_base;
                    for (uint32_t j = 0; j < model.head_dim; ++j) {
                        dot += q[query_base + j] * keys[cache_base + j];
                    }
                    scores[t] = static_cast<float>(dot) * attention_scale;
                    maximum = std::max(maximum, scores[t]);
                }
                double denominator = 0.0;
                for (uint32_t t = 0; t <= position; ++t) {
                    scores[t] = std::exp(scores[t] - maximum);
                    denominator += scores[t];
                }
                for (uint32_t t = 0; t <= position; ++t) {
                    const float probability =
                        scores[t] / static_cast<float>(denominator);
                    const size_t value_base = static_cast<size_t>(t) * kv_width + kv_base;
                    for (uint32_t j = 0; j < model.head_dim; ++j) {
                        attended[query_base + j] +=
                            probability * values[value_base + j];
                    }
                }
            }
            std::vector<float> projected;
            project(model.get(prefix + "attn.o_proj.weight"), attended, projected);
            for (uint32_t i = 0; i < d_model; ++i) x[i] += projected[i];

            std::vector<float> norm2;
            normalize(x, model.get(prefix + "ln_2.weight"), norm2);
            std::vector<float> gate, up;
            project(model.get(prefix + "mlp.w_gate.weight"), norm2, gate);
            project(model.get(prefix + "mlp.w_up.weight"), norm2, up);
            for (size_t i = 0; i < gate.size(); ++i) {
                const float sigmoid = 1.0f / (1.0f + std::exp(-gate[i]));
                gate[i] = gate[i] * sigmoid * up[i];
            }
            std::vector<float> mlp;
            project(model.get(prefix + "mlp.w_down.weight"), gate, mlp);
            for (uint32_t i = 0; i < d_model; ++i) x[i] += mlp[i];
        }

        std::vector<float> final;
        normalize(x, model.get("transformer.ln_f.weight"), final);
        logits.resize(model.vocab_size);
        for (uint32_t token_id = 0; token_id < model.vocab_size; ++token_id) {
            float logit = 0.0f;
            const size_t base = static_cast<size_t>(token_id) * d_model;
            for (uint32_t i = 0; i < d_model; ++i) {
                logit += final[i] * token_embedding.at(base + i);
            }
            logits[token_id] = logit;
        }
        return;
    }

    const uint32_t d_model = model.hidden;
    const uint32_t head_dim = d_model / model.heads;
    const Tensor& token_embedding = model.get("transformer.wte.weight");
    const Tensor& position_embedding = model.get("transformer.wpe.weight");
    std::vector<float> x(d_model);
    for (uint32_t i = 0; i < d_model; ++i) {
        x[i] = token_embedding.at(static_cast<size_t>(token) * d_model + i) +
               position_embedding.at(static_cast<size_t>(position) * d_model + i);
    }

    if (cache.keys.empty()) {
        cache.keys.resize(model.layers);
        cache.values.resize(model.layers);
        for (uint32_t l = 0; l < model.layers; ++l) {
            cache.keys[l].reserve(static_cast<size_t>(model.context) * d_model);
            cache.values[l].reserve(static_cast<size_t>(model.context) * d_model);
        }
    }

    for (uint32_t layer = 0; layer < model.layers; ++layer) {
        const std::string prefix = "transformer.h." + std::to_string(layer) + ".";
        std::vector<float> norm1;
        layer_norm(x, norm1, model.get(prefix + "ln_1.weight"), model.get(prefix + "ln_1.bias"));

        std::vector<float> qkv;
        linear(model.get(prefix + "attn.c_attn.weight"),
               model.get(prefix + "attn.c_attn.bias"), norm1, qkv);
        std::vector<float>& keys = cache.keys[layer];
        std::vector<float>& values = cache.values[layer];
        for (uint32_t i = 0; i < d_model; ++i) {
            keys.push_back(qkv[d_model + i]);
            values.push_back(qkv[2 * d_model + i]);
        }

        std::vector<float> attended(d_model, 0.0f);
        std::vector<float> scores(position + 1);
        const float scale = 1.0f / std::sqrt(static_cast<float>(head_dim));
        for (uint32_t h = 0; h < model.heads; ++h) {
            const uint32_t base = h * head_dim;
            float maximum = -std::numeric_limits<float>::infinity();
            for (uint32_t t = 0; t <= position; ++t) {
                double dot = 0.0;
                const size_t cache_base = static_cast<size_t>(t) * d_model + base;
                for (uint32_t j = 0; j < head_dim; ++j) {
                    dot += qkv[base + j] * keys[cache_base + j];
                }
                scores[t] = static_cast<float>(dot) * scale;
                if (scores[t] > maximum) maximum = scores[t];
            }
            double denominator = 0.0;
            for (uint32_t t = 0; t <= position; ++t) {
                scores[t] = std::exp(scores[t] - maximum);
                denominator += scores[t];
            }
            const float inv_denominator = 1.0f / static_cast<float>(denominator);
            for (uint32_t t = 0; t <= position; ++t) {
                const float probability = scores[t] * inv_denominator;
                const size_t value_base = static_cast<size_t>(t) * d_model + base;
                for (uint32_t j = 0; j < head_dim; ++j) {
                    attended[base + j] += probability * values[value_base + j];
                }
            }
        }

        std::vector<float> projected;
        linear(model.get(prefix + "attn.c_proj.weight"),
               model.get(prefix + "attn.c_proj.bias"), attended, projected);
        for (uint32_t i = 0; i < d_model; ++i) x[i] += projected[i];

        std::vector<float> norm2;
        layer_norm(x, norm2, model.get(prefix + "ln_2.weight"), model.get(prefix + "ln_2.bias"));
        std::vector<float> mlp;
        linear(model.get(prefix + "mlp.c_fc.weight"),
               model.get(prefix + "mlp.c_fc.bias"), norm2, mlp);
        const float gelu_scale = std::sqrt(2.0f / 3.14159265358979323846f);
        for (size_t i = 0; i < mlp.size(); ++i) {
            const float value = mlp[i];
            mlp[i] = 0.5f * value *
                     (1.0f + std::tanh(gelu_scale * (value + 0.044715f * value * value * value)));
        }
        std::vector<float> mlp_projected;
        linear(model.get(prefix + "mlp.c_proj.weight"),
               model.get(prefix + "mlp.c_proj.bias"), mlp, mlp_projected);
        for (uint32_t i = 0; i < d_model; ++i) x[i] += mlp_projected[i];
    }

    std::vector<float> final;
    layer_norm(x, final, model.get("transformer.ln_f.weight"),
               model.get("transformer.ln_f.bias"));
    logits.resize(model.vocab_size);
    for (uint32_t token_id = 0; token_id < model.vocab_size; ++token_id) {
        float logit = 0.0f;
        const size_t base = static_cast<size_t>(token_id) * d_model;
        for (uint32_t i = 0; i < d_model; ++i) {
            logit += final[i] * token_embedding.at(base + i);
        }
        logits[token_id] = logit;
    }
}

uint32_t next_random(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

int sample_next_token(const std::vector<float>& logits,
                      const std::vector<int>& history,
                      size_t prompt_length,
                      uint32_t& random_state,
                      bool use_sampling,
                      bool chat_sampling) {
    std::vector<float> adjusted = logits;
    const float repetition_penalty = chat_sampling ? 1.1f :
                                     use_sampling ? 1.15f : 1.1f;
    for (size_t i = prompt_length; i < history.size(); ++i) {
        const int token = history[i];
        if (token >= 0 && static_cast<size_t>(token) < adjusted.size()) {
            float& score = adjusted[token];
            score = score < 0.0f ? score * repetition_penalty
                                 : score / repetition_penalty;
        }
    }

    if (use_sampling && !chat_sampling && history.size() >= 2) {
        const int previous_a = history[history.size() - 2];
        const int previous_b = history[history.size() - 1];
        for (size_t i = 0; i + 2 < history.size(); ++i) {
            if (history[i] == previous_a && history[i + 1] == previous_b) {
                const int repeated = history[i + 2];
                if (repeated >= 0 && static_cast<size_t>(repeated) < adjusted.size()) {
                    adjusted[repeated] = -std::numeric_limits<float>::infinity();
                }
            }
        }
    }

    if (!use_sampling) {
        return static_cast<int>(std::distance(
            adjusted.begin(), std::max_element(adjusted.begin(), adjusted.end())));
    }

    const size_t top_k = 16;
    std::vector<size_t> candidates;
    for (size_t i = 0; i < adjusted.size(); ++i) {
        if (!std::isfinite(adjusted[i])) continue;
        size_t insert_at = candidates.size();
        for (size_t j = 0; j < candidates.size(); ++j) {
            if (adjusted[i] > adjusted[candidates[j]]) {
                insert_at = j;
                break;
            }
        }
        if (insert_at < top_k) {
            candidates.insert(candidates.begin() + insert_at, i);
            if (candidates.size() > top_k) candidates.pop_back();
        } else if (candidates.size() < top_k) {
            candidates.push_back(i);
        }
    }
    if (candidates.empty()) return static_cast<int>(std::distance(
        logits.begin(), std::max_element(logits.begin(), logits.end())));

    const float temperature = 0.8f;
    const float maximum = adjusted[candidates[0]];
    std::vector<double> probabilities(candidates.size());
    double total = 0.0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        probabilities[i] = std::exp((adjusted[candidates[i]] - maximum) / temperature);
        total += probabilities[i];
    }
    const double sample = (next_random(random_state) / 4294967296.0) * total;
    double cumulative = 0.0;
    for (size_t i = 0; i < candidates.size(); ++i) {
        cumulative += probabilities[i];
        if (sample < cumulative) return static_cast<int>(candidates[i]);
    }
    return static_cast<int>(candidates[0]);
}

uint32_t generation_seed() {
    static uint32_t sequence = 0x9e3779b9u;
    sequence += 0x6d2b79f5u;
#if defined(GEKKO) || defined(WIIU)
#ifdef WIIU
    const uint64_t ticks = static_cast<uint64_t>(OSGetTime());
#else
    const uint64_t ticks = SYS_Time();
#endif
    uint32_t seed = static_cast<uint32_t>(ticks) ^
                    static_cast<uint32_t>(ticks >> 32) ^
                    static_cast<uint32_t>(std::time(NULL));
#else
    const uint64_t ticks = static_cast<uint64_t>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    uint32_t seed = static_cast<uint32_t>(ticks) ^
                    static_cast<uint32_t>(ticks >> 32);
#endif
    seed ^= sequence;
    return seed ? seed : 1u;
}

#if !defined(GEKKO) && !defined(WIIU) && !defined(DS)
std::string read_prompt(const char* path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return "Once upon a time, there was a little cat named Lily.";
    std::string text;
    std::getline(input, text, '\0');
    return text;
}
#endif

std::string generate(const Model& model, const Tokenizer& tokenizer,
                     const std::string& prompt_text, int max_new_tokens,
                     bool use_sampling, bool chat_sampling = false) {
    std::vector<int> prompt = tokenizer.encode(prompt_text);
    if (prompt.empty()) prompt.push_back(0);
    if (prompt.size() > model.context) {
        prompt.erase(prompt.begin(), prompt.end() - model.context);
    }

    Cache cache;
    std::vector<int> generated;
    std::vector<int> history = prompt;
    std::vector<float> logits;
    uint32_t random_state = generation_seed();
    for (size_t i = 0; i < prompt.size(); ++i) {
        random_state ^= static_cast<uint32_t>(prompt[i]) + 0x9e3779b9u +
                        (random_state << 6) + (random_state >> 2);
    }
    if (random_state == 0) random_state = 1;
    for (size_t i = 0; i < prompt.size(); ++i) {
        model_step(model, cache, prompt[i], static_cast<uint32_t>(i), logits);
    }
    for (int i = 0; i < max_new_tokens && prompt.size() + generated.size() < model.context; ++i) {
        const int next = sample_next_token(
            logits, history, prompt.size(), random_state, use_sampling,
            chat_sampling);
        if (next == model.eos_id) break;
        generated.push_back(next);
        history.push_back(next);
        model_step(model, cache, next,
                   static_cast<uint32_t>(prompt.size() + generated.size() - 1), logits);
    }
    return tokenizer.decode(generated);
}

#if !defined(GEKKO) && !defined(WIIU) && !defined(DS)
void run(const char* weights_path, const char* tokenizer_path,
         const char* prompt_path, int max_new_tokens, bool requested_sampling) {
    Model model;
    Tokenizer tokenizer;
    model.load(weights_path);
    tokenizer.load(tokenizer_path);
    const bool use_sampling = model.architecture == 1 || requested_sampling;
    std::cout << generate(model, tokenizer, read_prompt(prompt_path), max_new_tokens,
                          use_sampling, model.architecture == 2 && requested_sampling)
              << std::endl;
}
#endif

}  // namespace

#if defined(GEKKO) || defined(WIIU) || defined(DS)
extern "C" {
#ifdef GEKKO
extern const uint8_t story_weights_start[];
extern const uint8_t story_weights_end[];
extern const uint8_t story_tokenizer_start[];
extern const uint8_t story_tokenizer_end[];
extern const uint8_t chat_weights_start[];
extern const uint8_t chat_weights_end[];
extern const uint8_t chat_tokenizer_start[];
extern const uint8_t chat_tokenizer_end[];
#endif
}

namespace {

#ifdef WIIU
char g_screen_text[8192];
size_t g_screen_text_size = 0;
void* g_screen_buffers[2] = {nullptr, nullptr};
bool g_proc_initialized = false;
bool g_vpad_initialized = false;
bool g_screen_initialized = false;
uint32_t g_buttons_down = 0;
bool g_touch_down = false;
bool g_touch_pending = false;
uint16_t g_touch_x = 0;
uint16_t g_touch_y = 0;
uint32_t g_touch_keyboard_start_row = 0;

void draw_screen_text() {
    for (uint32_t screen = 0; screen < 2; ++screen) {
        OSScreenClearBufferEx(static_cast<OSScreenID>(screen), 0x00000000);
        uint32_t row = 0;
        const char* cursor = g_screen_text;
        while (*cursor && row < 20) {
            char line[54];
            size_t length = 0;
            while (*cursor && *cursor != '\n' && length < sizeof(line) - 1) {
                line[length++] = *cursor++;
            }
            if (*cursor == '\n') ++cursor;
            line[length] = '\0';
            OSScreenPutFontEx(static_cast<OSScreenID>(screen), 0, row++, line);
        }
        OSScreenFlipBuffersEx(static_cast<OSScreenID>(screen));
    }
}
#elif defined(DS)
PrintConsole g_main_console;
PrintConsole g_touch_console;
int g_buttons_down = 0;
bool g_touch_pending = false;
uint16_t g_touch_x = 0;
uint16_t g_touch_y = 0;
#endif

void app_clear() {
#ifdef WIIU
    g_screen_text_size = 0;
    g_screen_text[0] = '\0';
    g_touch_pending = false;
#else
    consoleClear();
#endif
}

void app_printf(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
#ifdef WIIU
    char buffer[2048];
    const int written = std::vsnprintf(buffer, sizeof(buffer), format, arguments);
    if (written > 0) {
        const size_t available = sizeof(g_screen_text) - g_screen_text_size - 1;
        const size_t append_size = std::min(std::strlen(buffer), available);
        std::memcpy(g_screen_text + g_screen_text_size, buffer, append_size);
        g_screen_text_size += append_size;
        g_screen_text[g_screen_text_size] = '\0';
    }
#else
    std::vprintf(format, arguments);
#endif
    va_end(arguments);
}

void app_scan() {
#ifdef WIIU
    VPADStatus status;
    VPADReadError error;
    if (VPADRead(VPAD_CHAN_0, &status, 1, &error) > 0 &&
        error == VPAD_READ_SUCCESS) {
        g_buttons_down = status.trigger;
        if (status.tpNormal.touched && !g_touch_down) {
            VPADTouchData calibrated;
            VPADGetTPCalibratedPointEx(VPAD_CHAN_0, VPAD_TP_854X480,
                                       &calibrated, &status.tpNormal);
            if (calibrated.validity == VPAD_VALID) {
                g_touch_x = calibrated.x;
                g_touch_y = calibrated.y;
                g_touch_pending = true;
            }
        }
        g_touch_down = status.tpNormal.touched != 0;
    } else {
        g_buttons_down = 0;
        g_touch_down = false;
    }
#elif defined(DS)
    scanKeys();
    g_buttons_down = keysDown();
    if ((g_buttons_down & KEY_TOUCH) != 0) {
        touchPosition touch;
        touchRead(&touch);
        g_touch_x = touch.px;
        g_touch_y = touch.py;
        g_touch_pending = true;
    }
#else
    WPAD_ScanPads();
#endif
}

int app_buttons_down() {
#ifdef WIIU
    return static_cast<int>(g_buttons_down);
#elif defined(DS)
    return g_buttons_down;
#else
    return WPAD_ButtonsDown(0);
#endif
}

bool app_take_touch(int& row, int& column) {
#ifdef WIIU
    if (!g_touch_pending) return false;
    g_touch_pending = false;
    const uint32_t screen_row = g_touch_y / 24;
    if (screen_row < g_touch_keyboard_start_row ||
        screen_row >= g_touch_keyboard_start_row + 4) return false;
    row = static_cast<int>(screen_row - g_touch_keyboard_start_row);
    column = std::min(9, static_cast<int>(g_touch_x) / 80);
    return row < 4;
#elif defined(DS)
    if (!g_touch_pending) return false;
    g_touch_pending = false;
    if (g_touch_y >= 160) {
        row = 4;
        column = std::min(3, static_cast<int>(g_touch_x) / 64);
        return true;
    }
    row = std::min(3, static_cast<int>(g_touch_y) / 40);
    column = std::min(9, static_cast<int>(g_touch_x) / 26);
    return true;
#else
    (void)row;
    (void)column;
    return false;
#endif
}

#ifdef WIIU
void app_mark_touch_keyboard() {
    g_touch_keyboard_start_row = 0;
    uint32_t column = 0;
    for (size_t i = 0; i < g_screen_text_size; ++i) {
        if (g_screen_text[i] == '\n') {
            ++g_touch_keyboard_start_row;
            column = 0;
        } else if (column == 53) {
            ++g_touch_keyboard_start_row;
            column = 1;
        } else {
            ++column;
        }
    }
}
#elif defined(DS)
void app_mark_touch_keyboard() {
    consoleSelect(&g_touch_console);
    consoleClear();
    iprintf("Touch keys to type\n\n");
    iprintf("1 2 3 4 5 6 7 8 9 0\n\n");
    iprintf("Q W E R T Y U I O P\n\n");
    iprintf("A S D F G H J K L\n\n");
    iprintf("Z X C V B N M , . ?\n");
    iprintf("\n\n\n\n\n\n\n\n\n\n\n\n\n");
    iprintf("Generate  Delete  Space  Models\n");
    consoleSelect(&g_main_console);
}
#endif

void app_wait() {
#ifdef WIIU
    draw_screen_text();
    OSSleepTicks(OSMillisecondsToTicks(16));
#elif defined(DS)
    swiWaitForVBlank();
#else
    VIDEO_WaitVSync();
#endif
}

bool app_running() {
#ifdef WIIU
    return WHBProcIsRunning();
#elif defined(DS)
    return true;
#else
    return true;
#endif
}

bool app_usb_keyboard_connected() {
#ifdef GEKKO
    return USBKeyboard_IsConnected();
#else
    return false;
#endif
}

#ifdef WIIU
void app_platform_init() {
    WHBProcInit();
    g_proc_initialized = true;
    VPADInit();
    g_vpad_initialized = true;
    OSScreenInit();
    g_screen_initialized = true;
    for (uint32_t screen = 0; screen < 2; ++screen) {
        const uint32_t buffer_size =
            OSScreenGetBufferSizeEx(static_cast<OSScreenID>(screen));
        g_screen_buffers[screen] = MEMAllocFromDefaultHeapEx(buffer_size, 0x100);
        if (!g_screen_buffers[screen]) {
            throw std::runtime_error("Could not allocate Wii U screen buffers");
        }
        OSScreenSetBufferEx(static_cast<OSScreenID>(screen), g_screen_buffers[screen]);
        OSScreenEnableEx(static_cast<OSScreenID>(screen), TRUE);
    }
}
#elif defined(DS)
void app_platform_init() {
    videoSetMode(MODE_0_2D);
    videoSetModeSub(MODE_0_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    consoleInit(&g_main_console, 0, BgType_Text4bpp, BgSize_T_256x256,
                31, 0, false, true);
    consoleInit(&g_touch_console, 0, BgType_Text4bpp, BgSize_T_256x256,
                31, 0, true, true);
    consoleSelect(&g_main_console);
    sysSetCartOwner(true);
    sysSetCardOwner(true);
}
#endif

void app_platform_shutdown() {
#ifdef WIIU
    if (g_screen_initialized) OSScreenShutdown();
    for (uint32_t screen = 0; screen < 2; ++screen) {
        if (g_screen_buffers[screen]) {
            MEMFreeToDefaultHeap(g_screen_buffers[screen]);
            g_screen_buffers[screen] = nullptr;
        }
    }
    if (g_vpad_initialized) VPADShutdown();
    if (g_proc_initialized) WHBProcShutdown();
#endif
}

std::string prompt_text;
std::vector<std::pair<std::string, std::string> > chat_history;
#ifdef DS
int ds_selected_model = 0;
const char* ds_model_names[] = {
    "MicroBananaMind-v1",
    "Supra2-Nano",
    "Supra-Mini-v6-1M"
};
const uint32_t ds_model_weight_offsets[] = {
    DS_ROM_MICROBANANA_WEIGHTS_OFFSET,
    DS_ROM_SUPRA2_NANO_WEIGHTS_OFFSET,
    DS_ROM_SUPRA_MINI_V6_1M_WEIGHTS_OFFSET
};
const uint32_t ds_model_weight_sizes[] = {
    DS_ROM_MICROBANANA_WEIGHTS_SIZE,
    DS_ROM_SUPRA2_NANO_WEIGHTS_SIZE,
    DS_ROM_SUPRA_MINI_V6_1M_WEIGHTS_SIZE
};
const uint32_t ds_model_tokenizer_offsets[] = {
    DS_ROM_MICROBANANA_TOKENIZER_OFFSET,
    DS_ROM_SUPRA2_NANO_TOKENIZER_OFFSET,
    DS_ROM_SUPRA_MINI_V6_1M_TOKENIZER_OFFSET
};
const uint32_t ds_model_tokenizer_sizes[] = {
    DS_ROM_MICROBANANA_TOKENIZER_SIZE,
    DS_ROM_SUPRA2_NANO_TOKENIZER_SIZE,
    DS_ROM_SUPRA_MINI_V6_1M_TOKENIZER_SIZE
};
const size_t ds_model_replies[] = {24, 24, 16};
#endif
#ifdef DS
const size_t kMaxPromptLength = 80;
#else
const size_t kMaxPromptLength = 256;
#endif
#ifdef WIIU
const size_t kNanoChatWiiContext = 4096;
const size_t kMediumChatWiiContext = 3072;
const size_t kNanoContinuationWiiContext = 4096;
const size_t kProPreviewChatWiiContext = 3072;
const size_t k25ProWiiContext = 3072;
const size_t kSmolLM2WiiContext = 2048;
const size_t kSmolLM2InstructWiiContext = 2048;
const size_t kGPT2WiiContext = 1024;
const size_t kNanoChatMaxReply = 256;
const size_t kMediumChatMaxReply = 128;
const size_t kNanoContinuationMaxReply = 256;
const size_t kProPreviewChatMaxReply = 256;
const size_t k25ProMaxReply = 256;
const size_t kSmolLM2MaxReply = 256;
const size_t kSmolLM2InstructMaxReply = 128;
const size_t kGPT2MaxReply = 128;
#elif defined(DS)
const size_t kNanoChatWiiContext = 128;
const size_t kMediumChatWiiContext = 128;
const size_t kNanoContinuationWiiContext = 128;
const size_t kProPreviewChatWiiContext = 128;
const size_t kSmolLM2InstructWiiContext = 128;
const size_t kNanoChatMaxReply = 0;
const size_t kMediumChatMaxReply = 0;
const size_t kNanoContinuationMaxReply = 0;
const size_t kProPreviewChatMaxReply = 0;
const size_t k25ProMaxReply = 0;
const size_t kSmolLM2MaxReply = 0;
const size_t kSmolLM2InstructMaxReply = 0;
const size_t kGPT2MaxReply = 0;
#else
const size_t kNanoChatWiiContext = 2048;
const size_t kMediumChatWiiContext = 512;
const size_t kNanoContinuationWiiContext = 2048;
const size_t kNanoChatMaxReply = 128;
const size_t kMediumChatMaxReply = 64;
const size_t kNanoContinuationMaxReply = 128;
#endif
const char* kKeyboardRows[] = {
    "1234567890",
    "QWERTYUIOP",
    "ASDFGHJKL ",
    "ZXCVBNM.,?!"
};
const char* kShiftedKeyboardRows[] = {
    "!@#$%^&*()",
    "-_=+[]{}\\~",
    ";:'\",<>./?",
    "(){}<>[]|~"
};
int key_row = 0;
int key_column = 0;
bool shift_active = false;
bool caps_lock = false;

#ifdef GEKKO
void on_usb_key(char symbol) {
    if (symbol == '\b' || symbol == 0x7f) {
        if (!prompt_text.empty()) prompt_text.erase(prompt_text.size() - 1);
    } else if (symbol == '\r' || symbol == '\n') {
        return;
    } else if (symbol >= 32 && symbol <= 126 &&
               prompt_text.size() < kMaxPromptLength) {
        prompt_text += symbol;
    }
}
#endif

void move_cursor(int row_delta, int column_delta) {
    key_row = (key_row + row_delta + 4) % 4;
    key_column = (key_column + column_delta + 10) % 10;
    for (int attempts = 0; attempts < 40 &&
         kKeyboardRows[key_row][key_column] == ' '; ++attempts) {
        key_column = (key_column + (column_delta < 0 ? 9 : 1)) % 10;
    }
}

char keyboard_key(int row, int column) {
    if (shift_active) return kShiftedKeyboardRows[row][column];
    char key = kKeyboardRows[row][column];
    if (key >= 'A' && key <= 'Z') {
        const bool uppercase = caps_lock;
        if (!uppercase) key = static_cast<char>(key - 'A' + 'a');
    }
    return key;
}

void draw_model_menu(int selected) {
    app_clear();
#ifdef DS
    app_printf("DS Intelligence - select model\n\n");
    app_printf("%s MicroBananaMind-v1 (base)\n", selected == 0 ? ">" : " ");
    app_printf("%s Supra2-Nano (base)\n", selected == 1 ? ">" : " ");
    app_printf("%s Supra-Mini-v6-1M (base)\n\n", selected == 2 ? ">" : " ");
    app_printf("All are base models, not chat-tuned.\n");
    app_printf("Short prompts/replies fit DS memory and speed.\n\n");
    app_printf("D-pad: select  A: choose  B: quit\n");
#else
#ifdef WIIU
    app_printf("Wii Ran AI U - select a model\n\n");
#else
    app_printf("Wii Ran AI - select a model\n\n");
#endif
    app_printf("%s StoryBananaMind-7.5M (stories)\n",
                selected == 0 ? ">" : " ");
    app_printf("%s BananaMind 2 Nano Continue\n",
                selected == 1 ? ">" : " ");
    app_printf("%s BananaMind 2 Nano Chat (experimental)\n",
                selected == 2 ? ">" : " ");
    app_printf("%s BananaMind 2 Medium Chat (experimental)\n",
                selected == 3 ? ">" : " ");
    app_printf("%s BananaMind 2 Pro Preview Chat (experimental)\n",
                selected == 4 ? ">" : " ");
    app_printf("%s BananaMind 2.5 Pro Continue (base)\n\n",
                selected == 5 ? ">" : " ");
    app_printf("%s SmolLM2-135M Continue (base)\n",
                selected == 6 ? ">" : " ");
    app_printf("%s GPT-2 124M Continue (base)\n\n",
                selected == 7 ? ">" : " ");
    app_printf("%s SmolLM2-135M-Instruct Chat\n\n",
                selected == 8 ? ">" : " ");
    app_printf("D-pad: select   A: choose   B: quit   HOME: system menu\n");
#endif
}

std::string lowercase_ascii(const std::string& text) {
    std::string result = text;
    for (size_t i = 0; i < result.size(); ++i) {
        if (result[i] >= 'A' && result[i] <= 'Z') {
            result[i] = static_cast<char>(result[i] - 'A' + 'a');
        }
    }
    return result;
}

std::string make_chat_prompt(const Tokenizer& tokenizer,
                             const std::string& user_message,
                             size_t context,
                             size_t max_reply,
                             bool lowercase_user_text) {
    const std::string system_prompt = "You are a concise and helpful assistant.";
    size_t first_turn = 0;
    std::string prompt;
    while (true) {
        prompt = "<|bos|><|system|>\n" + system_prompt + "\n";
        for (size_t i = first_turn; i < chat_history.size(); ++i) {
            const std::string& previous_user = chat_history[i].first;
            prompt += "<|user|>\n" +
                      (lowercase_user_text ? lowercase_ascii(previous_user)
                                           : previous_user) +
                      "<|assistant|>\n" + chat_history[i].second +
                      "<|eos|>\n";
        }
        prompt += "<|user|>\n" +
                  (lowercase_user_text ? lowercase_ascii(user_message)
                                       : user_message) +
                  "<|assistant|>\n";
        if (tokenizer.encode(prompt).size() + max_reply <= context) return prompt;
        if (first_turn >= chat_history.size()) {
            throw std::runtime_error("Message is too long for the selected chat context");
        }
        ++first_turn;
    }
}

std::string make_smollm2_instruct_prompt(const Tokenizer& tokenizer,
                                         const std::string& user_message,
                                         size_t context,
                                         size_t max_reply) {
    const std::string system_message =
        "<|im_start|>system\n"
        "You are a helpful AI assistant named SmolLM, trained by Hugging Face"
        "<|im_end|>\n";
    size_t first_turn = 0;
    std::string prompt;
    while (true) {
        prompt = system_message;
        for (size_t i = first_turn; i < chat_history.size(); ++i) {
            prompt += "<|im_start|>user\n" + chat_history[i].first +
                      "<|im_end|>\n<|im_start|>assistant\n" +
                      chat_history[i].second + "<|im_end|>\n";
        }
        prompt += "<|im_start|>user\n" + user_message +
                  "<|im_end|>\n<|im_start|>assistant\n";
        if (tokenizer.encode(prompt).size() + max_reply <= context) return prompt;
        if (first_turn >= chat_history.size()) {
            throw std::runtime_error("Message is too long for the selected chat context");
        }
        ++first_turn;
    }
}

void draw_input_screen(bool usb_keyboard, bool chat_model,
                       bool continuation_model, bool base_25_pro_model = false,
                       bool smollm2_continuation_model = false,
                       bool gpt2_continuation_model = false,
                       bool smollm2_instruct_model = false) {
#ifdef DS
    (void)usb_keyboard;
    (void)continuation_model;
    (void)base_25_pro_model;
    (void)smollm2_continuation_model;
    (void)gpt2_continuation_model;
    (void)smollm2_instruct_model;
#endif
#ifdef WIIU
    (void)usb_keyboard;
#endif
    app_clear();
#ifdef DS
    app_printf("%s - text continuation\n\n", ds_model_names[ds_selected_model]);
#else
    app_printf(smollm2_instruct_model ? "SmolLM2-135M-Instruct - enter a message\n\n" :
                chat_model ? "BananaMind Chat - enter a message\n\n" :
                base_25_pro_model ? "BananaMind 2.5 Pro - enter continuation text\n\n" :
                smollm2_continuation_model ? "SmolLM2-135M - enter continuation text\n\n" :
                gpt2_continuation_model ? "GPT-2 124M - enter continuation text\n\n" :
                continuation_model ? "Nano Continue - enter a text prompt\n\n" :
#ifdef WIIU
                                     "Wii Ran AI U - type a story prompt\n\n");
#else
                                     "Wii Ran AI - type a story prompt\n\n");
#endif
#endif
    if (chat_model) {
        app_printf("Experimental: replies may be wrong or incoherent.\n\n");
    }
#ifdef WIIU
    const std::string visible_prompt = prompt_text.size() > 90
        ? "..." + prompt_text.substr(prompt_text.size() - 90)
        : prompt_text;
    app_printf("Prompt (max %u chars; tail shown):\n%s_\n\n",
               static_cast<unsigned>(kMaxPromptLength), visible_prompt.c_str());
#elif !defined(DS)
    app_printf("Prompt (max %u chars):\n%s_\n\n",
               static_cast<unsigned>(kMaxPromptLength), prompt_text.c_str());
#endif
#ifdef WIIU
    app_printf("GamePad touch: type keys. L: Shift  R: Caps Lock\n");
    app_printf("D-pad: move  A: type  B: delete  -: space\n");
    app_printf("+: generate  ZL: model selection  HOME: system menu\n\n\n\n");
#elif defined(DS)
    app_printf("Prompt (max %u chars):\n%s_\n\n",
               static_cast<unsigned>(kMaxPromptLength), prompt_text.c_str());
    app_printf("D-pad + A: type   B: delete   X: Shift   Y: Caps\n");
    app_printf("Select: space   R: generate   L: model selection\n");
#else
    if (usb_keyboard) {
        app_printf("USB keyboard connected: type directly\n");
    } else {
        app_printf("USB keyboard not detected; use Wii Remote\n");
    }
    app_printf("1: Shift %s   2: Caps Lock %s\n\n",
                shift_active ? "ON" : "off",
                caps_lock ? "ON" : "off");
#endif
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 10; ++column) {
            const char key = keyboard_key(row, column);
            if (key == ' ') {
#ifdef WIIU
                app_printf("     ");
#else
                app_printf("    ");
#endif
            } else if (row == key_row && column == key_column) {
#ifdef WIIU
                app_printf("[%c]  ", key);
#else
                app_printf("[%c] ", key);
#endif
            } else {
#ifdef WIIU
                app_printf(" %c   ", key);
#else
                app_printf(" %c  ", key);
#endif
            }
        }
        app_printf("\n");
    }
#if !defined(WIIU) && !defined(DS)
    app_printf("\nRemote: D-pad move, A type, B delete\n");
    app_printf("1: Shift/symbols (one key)   2: Caps Lock\n");
    app_printf("Minus: space   Plus: generate   ZL: model selection\n");
#endif
#if defined(WIIU) || defined(DS)
    app_mark_touch_keyboard();
#endif
}

}  // namespace

int main() {
#ifdef GEKKO
    VIDEO_Init();
    WPAD_Init();
    GXRModeObj* mode = VIDEO_GetPreferredMode(NULL);
    void* framebuffer = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(framebuffer, 20, 20, mode->fbWidth, mode->xfbHeight,
                 mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(framebuffer);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    if (mode->viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
#endif
#if !defined(DS)
    std::ios::sync_with_stdio(false);
#endif
    try {
#if defined(WIIU) || defined(DS)
        app_platform_init();
#endif
        int selected_model = 0;
        while (app_running()) {
            while (app_running()) {
                draw_model_menu(selected_model);
                app_scan();
                const int buttons = app_buttons_down();
                if (buttons & WPAD_BUTTON_B) {
                    app_platform_shutdown();
                    return 0;
                }
#ifdef DS
                if (buttons & WPAD_BUTTON_UP) selected_model = (selected_model + 2) % 3;
                if (buttons & WPAD_BUTTON_DOWN) selected_model = (selected_model + 1) % 3;
#else
                if (buttons & WPAD_BUTTON_UP) selected_model = (selected_model + 8) % 9;
                if (buttons & WPAD_BUTTON_DOWN) selected_model = (selected_model + 1) % 9;
#endif
                if (buttons & WPAD_BUTTON_A) break;
                app_wait();
            }
            if (!app_running()) break;
#ifdef DS
            ds_selected_model = selected_model;
            const bool nano_continuation_model = true;
            const bool smollm2_continuation_model = false;
            const bool gpt2_continuation_model = false;
            const bool smollm2_instruct_model = false;
            const bool chat_model = false;
            const bool medium_chat_model = false;
            const bool pro_preview_chat_model = false;
            const bool base_25_pro_model = false;
#else
            const bool nano_continuation_model =
                selected_model == 1;
            const bool smollm2_continuation_model = selected_model == 6;
            const bool gpt2_continuation_model = selected_model == 7;
            const bool smollm2_instruct_model = selected_model == 8;
            const bool base_continuation_model =
                nano_continuation_model || selected_model == 5 ||
                smollm2_continuation_model || gpt2_continuation_model;
            const bool chat_model =
                selected_model == 2 || selected_model == 3 ||
                selected_model == 4 || smollm2_instruct_model;
            const bool medium_chat_model = selected_model == 3;
            const bool pro_preview_chat_model = selected_model == 4;
            const bool base_25_pro_model = selected_model == 5;
#endif
            app_printf("\nLoading %s...\n",
#ifdef DS
                        ds_model_names[selected_model]);
#else
                        selected_model == 0 ? "StoryBananaMind-7.5M" :
                        selected_model == 1 ? "BananaMind 2 Nano" :
                        selected_model == 5 ? "BananaMind 2.5 Pro" :
                        smollm2_continuation_model ? "SmolLM2-135M" :
                        smollm2_instruct_model ? "SmolLM2-135M-Instruct" :
                        gpt2_continuation_model ? "GPT-2 124M" :
                        selected_model == 2 ? "BananaMind 2 Nano Chat" :
                        medium_chat_model ? "BananaMind 2 Medium Chat" :
                        pro_preview_chat_model ? "BananaMind 2 Pro Preview Chat" :
                                                 "BananaMind 2.5 Pro");
#endif
#ifdef WIIU
            app_wait();
            app_clear();
#endif
            Model model;
            Tokenizer tokenizer;
#ifdef DS
            model.load_cartridge(ds_model_weight_offsets[selected_model],
                                 ds_model_weight_sizes[selected_model]);
            tokenizer.load_cartridge(ds_model_tokenizer_offsets[selected_model],
                                     ds_model_tokenizer_sizes[selected_model]);
#else
#ifdef WIIU
            const char* model_names[] = {
                "story-wii-weights.bin", "nano-continuation-wii-weights.bin",
                "chat-wii-weights.bin", "medium-chat-wii-weights.bin",
                "pro-preview-chat-wii-weights.bin", "25-pro-wii-weights.bin",
                "smollm2-135m-wii-weights.bin", "gpt2-wii-weights.bin",
                "smollm2-135m-instruct-wii-weights.bin"
            };
            const char* tokenizer_names[] = {
                "story-wii-tokenizer.bin", "nano-continuation-wii-tokenizer.bin",
                "chat-wii-tokenizer.bin", "medium-chat-wii-tokenizer.bin",
                "pro-preview-chat-wii-tokenizer.bin", "25-pro-wii-tokenizer.bin",
                "smollm2-135m-wii-tokenizer.bin", "gpt2-wii-tokenizer.bin",
                "smollm2-135m-instruct-wii-tokenizer.bin"
            };
            char model_path[128];
            char tokenizer_path[128];
            std::snprintf(model_path, sizeof(model_path), "/vol/content/%s",
                          model_names[selected_model]);
            std::snprintf(tokenizer_path, sizeof(tokenizer_path), "/vol/content/%s",
                          tokenizer_names[selected_model]);
            model.load_file(model_path);
            tokenizer.load(tokenizer_path);
#else
            if (nano_continuation_model) {
                if (!fatInitDefault()) {
                    throw std::runtime_error("Could not mount the SD card");
                }
                model.load_file("sd:/apps/wii-ran-ai/nano-continuation-wii-weights.bin");
                tokenizer.load("sd:/apps/wii-ran-ai/nano-continuation-wii-tokenizer.bin");
            } else if (selected_model == 2) {
                model.load(chat_weights_start,
                           static_cast<size_t>(chat_weights_end - chat_weights_start));
                tokenizer.load(chat_tokenizer_start,
                               static_cast<size_t>(chat_tokenizer_end - chat_tokenizer_start));
            } else if (smollm2_instruct_model) {
                model.load_file(
                    "/vol/content/smollm2-135m-instruct-wii-weights.bin");
                tokenizer.load(
                    "/vol/content/smollm2-135m-instruct-wii-tokenizer.bin");
            } else if (medium_chat_model) {
                if (!fatInitDefault()) {
                    throw std::runtime_error("Could not mount the SD card");
                }
                model.load_file("sd:/apps/wii-ran-ai/medium-chat-wii-weights.bin");
                tokenizer.load("sd:/apps/wii-ran-ai/medium-chat-wii-tokenizer.bin");
            } else {
                model.load(story_weights_start,
                           static_cast<size_t>(story_weights_end - story_weights_start));
                tokenizer.load(story_tokenizer_start,
                               static_cast<size_t>(story_tokenizer_end - story_tokenizer_start));
            }
#endif
#endif

#ifdef GEKKO
            const bool keyboard_ready = KEYBOARD_Init(on_usb_key) >= 0;
#else
            const bool keyboard_ready = false;
#endif
            bool return_to_model_menu = false;
            int previous_buttons = 0;
            std::string previous_prompt;
            while (app_running() && !return_to_model_menu) {
                draw_input_screen(keyboard_ready && app_usb_keyboard_connected(), chat_model,
                                  nano_continuation_model, base_25_pro_model,
                                  smollm2_continuation_model, gpt2_continuation_model,
                                  smollm2_instruct_model);
                bool generate_story = false;
                while (app_running() && !generate_story) {
                    app_scan();
                    const int buttons = app_buttons_down();
                    if (buttons & WPAD_BUTTON_BACK) {
                        return_to_model_menu = true;
                        break;
                    }
                    if (buttons & WPAD_BUTTON_LEFT) move_cursor(0, -1);
                    if (buttons & WPAD_BUTTON_RIGHT) move_cursor(0, 1);
                    if (buttons & WPAD_BUTTON_UP) move_cursor(-1, 0);
                    if (buttons & WPAD_BUTTON_DOWN) move_cursor(1, 0);
                    if (buttons & WPAD_BUTTON_1) shift_active = !shift_active;
                    if (buttons & WPAD_BUTTON_2) caps_lock = !caps_lock;
                    if (buttons & WPAD_BUTTON_A) {
                        char selected = keyboard_key(key_row, key_column);
                        if (selected && prompt_text.size() < kMaxPromptLength) {
                            prompt_text += selected;
                            if (shift_active) shift_active = false;
                        }
                    }
                    if ((buttons & WPAD_BUTTON_B) && !prompt_text.empty()) {
                        prompt_text.erase(prompt_text.size() - 1);
                    }
                    if ((buttons & WPAD_BUTTON_MINUS) &&
                        prompt_text.size() < kMaxPromptLength) {
                        prompt_text += ' ';
                    }
                    int touched_row;
                    int touched_column;
                    if (app_take_touch(touched_row, touched_column)) {
                        if (touched_row == 4) {
                            if (touched_column == 0) {
                                generate_story = true;
                            } else if (touched_column == 1) {
                                if (!prompt_text.empty()) {
                                    prompt_text.erase(prompt_text.size() - 1);
                                }
                            } else if (touched_column == 2 &&
                                       prompt_text.size() < kMaxPromptLength) {
                                prompt_text += ' ';
                            } else if (touched_column == 3) {
                                return_to_model_menu = true;
                                break;
                            }
                        } else {
                            key_row = touched_row;
                            key_column = touched_column;
                            const char selected = keyboard_key(key_row, key_column);
                            if (selected && prompt_text.size() < kMaxPromptLength) {
                                prompt_text += selected;
                                if (shift_active) shift_active = false;
                            }
                        }
                    }
                    if (buttons & WPAD_BUTTON_PLUS) generate_story = true;
                    if (buttons != previous_buttons || prompt_text != previous_prompt) {
                        draw_input_screen(keyboard_ready && app_usb_keyboard_connected(),
                                          chat_model, nano_continuation_model,
                                          base_25_pro_model, smollm2_continuation_model,
                                          gpt2_continuation_model, smollm2_instruct_model);
                    }
                    previous_buttons = buttons;
                    previous_prompt = prompt_text;
                    app_wait();
                }
                if (return_to_model_menu || !app_running()) break;

                draw_input_screen(keyboard_ready && app_usb_keyboard_connected(), chat_model,
                                  nano_continuation_model, base_25_pro_model,
                                  smollm2_continuation_model, gpt2_continuation_model,
                                  smollm2_instruct_model);
                app_printf("\n\n%s...\n", chat_model ? "Thinking" :
                            nano_continuation_model ? "Continuing" : "Generating");
#ifdef WIIU
                app_wait();
                app_clear();
#endif
                std::string continuation;
                try {
                    const std::string active_prompt = smollm2_instruct_model
                        ? make_smollm2_instruct_prompt(
                              tokenizer, prompt_text, kSmolLM2InstructWiiContext,
                              kSmolLM2InstructMaxReply)
                        : chat_model
                        ? make_chat_prompt(
                              tokenizer, prompt_text,
                              pro_preview_chat_model ? kProPreviewChatWiiContext
                              : medium_chat_model ? kMediumChatWiiContext
                              : kNanoChatWiiContext,
                              pro_preview_chat_model ? kProPreviewChatMaxReply
                              : medium_chat_model ? kMediumChatMaxReply
                              : kNanoChatMaxReply,
                              medium_chat_model || pro_preview_chat_model)
                        : prompt_text;
                    continuation = generate(
                        model, tokenizer, active_prompt,
#ifdef DS
                        static_cast<int>(ds_model_replies[selected_model]),
#else
                        chat_model
                            ? static_cast<int>(smollm2_instruct_model
                                                   ? kSmolLM2InstructMaxReply
                                                   : medium_chat_model
                                                   ? kMediumChatMaxReply
                                                   : pro_preview_chat_model
                                                     ? kProPreviewChatMaxReply
                                                     : kNanoChatMaxReply)
                            : base_continuation_model
                                  ? static_cast<int>(smollm2_continuation_model
                                                         ? kSmolLM2MaxReply
                                                         : gpt2_continuation_model
                                                           ? kGPT2MaxReply
                                                           : base_25_pro_model
                                                             ? k25ProMaxReply
                                                             : kNanoContinuationMaxReply)
                                  : 80,
#endif
                        true, chat_model);
                } catch (const std::exception& e) {
                    app_clear();
                    app_printf("Could not generate a reply:\n%s\n\n", e.what());
                    app_printf("Edit the message and try again; ZL returns to model selection.\n");
                    app_scan();
                    if (app_buttons_down() & WPAD_BUTTON_BACK) {
                        return_to_model_menu = true;
                        break;
                    }
                    app_wait();
                    continue;
                }

                if (chat_model) {
                    chat_history.push_back(std::make_pair(prompt_text, continuation));
                    if (chat_history.size() > 32) chat_history.erase(chat_history.begin());
#ifdef WIIU
                    app_clear();
#endif
                    app_printf("\nYou: %s\n\nAssistant: %s\n\n",
                                prompt_text.c_str(), continuation.c_str());
                } else {
#ifdef WIIU
                    app_clear();
#endif
                    app_printf("\n\n%s\n\n", continuation.c_str());
                }
                app_printf("Press A or Plus for another %s, ZL for model selection.\n",
                            chat_model ? "message" : "prompt");
                while (app_running()) {
                    app_scan();
                    const int buttons = app_buttons_down();
                    if (buttons & WPAD_BUTTON_BACK) {
                        return_to_model_menu = true;
                        break;
                    }
                    if (buttons & (WPAD_BUTTON_A | WPAD_BUTTON_PLUS)) {
                        prompt_text.clear();
                        break;
                    }
                    app_wait();
                }
            }
#ifdef GEKKO
            if (keyboard_ready) KEYBOARD_Deinit();
#endif
            if (return_to_model_menu) {
                prompt_text.clear();
                chat_history.clear();
                shift_active = false;
            }
        }
    } catch (const std::exception& e) {
        app_printf("Error: %s\n", e.what());
    }
    app_printf("\n\nPress B to exit.\n");
    while (app_running()) {
        app_scan();
        if (app_buttons_down() & WPAD_BUTTON_B) break;
        app_wait();
    }
    app_platform_shutdown();
    return 0;
}
#else
int main(int argc, char** argv) {
    const char* weights = argc > 1 ? argv[1] : "story-wii-weights.bin";
    const char* tokenizer = argc > 2 ? argv[2] : "story-wii-tokenizer.bin";
    const char* prompt = argc > 3 ? argv[3] : "prompt.txt";
    const int max_new_tokens = argc > 4 ? std::atoi(argv[4]) : 32;
    const bool use_sampling = argc > 5 && std::atoi(argv[5]) != 0;
    try {
        if (argc > 5 && std::strcmp(argv[5], "--encode") == 0) {
            Model model;
            Tokenizer tokenizer_data;
            model.load(weights);
            tokenizer_data.load(tokenizer);
            const std::vector<int> ids = tokenizer_data.encode(read_prompt(prompt));
            for (size_t i = 0; i < ids.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << ids[i];
            }
            std::cout << std::endl;
            return 0;
        }
        run(weights, tokenizer, prompt, max_new_tokens, use_sampling);
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return 1;
    }
    return 0;
}
#endif

#include "hi_yaka_pn532.h"

#include "config.h"

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <memory>

#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <pn532-ndef.h>

namespace {
constexpr char kTag[] = "HiYaKaPN532";
#if CONFIG_HI_YAKA_FIRST_ARTICLE
// First-article latency comparison. The other I2C devices keep their defaults.
constexpr uint32_t kNfcClockHz = 400000;
#else
constexpr uint32_t kNfcClockHz = YAKA_I2C_FREQUENCY_HZ;
#endif

constexpr uint16_t kNdefCommandTimeoutMs = 125;
constexpr size_t kPreviewBytes = 192;
constexpr size_t kWritableTextBytes = 48;
constexpr int kType2FirstPage = 4;
constexpr size_t kType2PageBytes = 4;
constexpr size_t kType2CcPage = 3;
constexpr uint8_t kType2Magic = 0xE1;
constexpr uint8_t kType2MaxCcSize = 0x6F;                          // At most 888 bytes.
constexpr size_t kType4NdefFileCapacity = kWritableTextBytes + 9;  // NLEN + Text record.

using NdefMessage =
    std::unique_ptr<pn532_ndef_message_parsed_t, decltype(&pn532_ndef_free_parsed_message)>;

pn532_uid_t MakeTarget(const HiYaKaNfcTag& tag) {
    pn532_uid_t target{};
    std::copy_n(tag.uid.begin(), tag.uid_length, target.uid);
    target.uid_length = tag.uid_length;
    target.tg = tag.target_number;
    target.sak = tag.sak;
    target.atqa = tag.atqa;
    pn532_14443_detect_card_type_and_capacity(&target, &target.blocks_count, &target.block_size);
    return target;
}

bool IsValidUid(const HiYaKaNfcTag& tag) {
    return tag.uid_length == 4 || tag.uid_length == 7 || tag.uid_length == 10;
}

const char* CardType(const pn532_uid_t& target) {
    switch (target.subtype) {
        case PN532_MIFARE_NTAG213:
            return "NTAG213";
        case PN532_MIFARE_NTAG215:
            return "NTAG215";
        case PN532_MIFARE_NTAG216:
            return "NTAG216";
        case PN532_MIFARE_CLASSIC_MINI:
            return "MIFARE Classic Mini";
        case PN532_MIFARE_CLASSIC_1K:
            return "MIFARE Classic 1K";
        case PN532_MIFARE_CLASSIC_4K:
            return "MIFARE Classic 4K";
        case PN532_MIFARE_PLUS_2K:
        case PN532_MIFARE_PLUS_4K:
            return "MIFARE Plus";
        case PN532_MIFARE_DESFIRE:
            return "ISO-DEP (Type A)";
        default:
            return "ISO 14443-A";
    }
}

// A verified GET_VERSION signature is required for writes. A Type 2 CC size
// or a manufacturer byte in the UID by itself does not identify a silicon model.
pn532_nfc_type_t ReadNtagModel(pn532_t* device, bool* needs_reselect) {
    constexpr uint8_t command = 0x60;
    std::array<uint8_t, 8> version{};
    size_t size = version.size();
    *needs_reselect = !pn532_in_communicate_thru(device, &command, 1, version.data(), &size,
                                                 kNdefCommandTimeoutMs);
    if (*needs_reselect || size != version.size() || version[0] != 0x00 || version[1] != 0x04 ||
        version[2] != 0x04 || version[3] != 0x02 || version[4] != 0x01 || version[5] != 0x00 ||
        version[7] != 0x03) {
        return PN532_MIFARE_UNKNOWN;
    }
    switch (version[6]) {
        case 0x0F:
            return PN532_MIFARE_NTAG213;
        case 0x11:
            return PN532_MIFARE_NTAG215;
        case 0x13:
            return PN532_MIFARE_NTAG216;
        default:
            return PN532_MIFARE_UNKNOWN;
    }
}

HiYaKaNdefStatus MapNdefStatus(pn532_ndef_result_t status) {
    switch (status) {
        case PN532_NDEF_OK:
            return HiYaKaNdefStatus::kOk;
        case PN532_NDEF_ERR_NO_NDEF:
            return HiYaKaNdefStatus::kEmpty;
        case PN532_NDEF_ERR_READ_ONLY:
        case PN532_NDEF_ERR_ACCESS_DENIED:
            return HiYaKaNdefStatus::kReadOnly;
        case PN532_NDEF_ERR_CARD_FULL:
            return HiYaKaNdefStatus::kTooLarge;
        case PN532_NDEF_ERR_UNSUPPORTED:
            return HiYaKaNdefStatus::kUnsupported;
        default:
            return HiYaKaNdefStatus::kIoError;
    }
}

void AppendPreviewCodepoint(std::string* output, uint32_t value) {
    if (value == '\r' || value == '\t') {
        value = ' ';
    }
    // Strip control characters and formatting controls for bidirectional text.
    if ((value < 0x20 && value != '\n') || (value >= 0x7F && value <= 0x9F) ||
        (value >= 0x202A && value <= 0x202E) || (value >= 0x2066 && value <= 0x2069)) {
        return;
    }
    if (value < 0x80) {
        output->push_back(static_cast<char>(value));
        return;
    }
    const size_t n = value < 0x800 ? 2 : (value < 0x10000 ? 3 : 4);
    if (output->size() + n > kPreviewBytes) {
        return;
    }
    constexpr std::array<uint8_t, 5> prefixes = {0, 0, 0xC0, 0xE0, 0xF0};
    std::array<char, 4> bytes{};
    for (size_t remaining = n - 1; remaining > 0; --remaining) {
        bytes[remaining] = static_cast<char>(0x80 | (value & 0x3F));
        value >>= 6;
    }
    bytes[0] = static_cast<char>(prefixes[n] | value);
    output->append(bytes.data(), n);
}

std::string Utf8Preview(std::string_view input) {
    std::string output;
    output.reserve(std::min(input.size(), kPreviewBytes));
    while (!input.empty() && output.size() + 4 <= kPreviewBytes) {
        uint8_t lead = input.front();
        input.remove_prefix(1);
        if (lead < 0x80) {
            AppendPreviewCodepoint(&output, lead);
            continue;
        }
        if (lead < 0xC2 || lead > 0xF4) {
            AppendPreviewCodepoint(&output, 0xFFFD);
            continue;
        }
        size_t n = lead < 0xE0 ? 1 : (lead < 0xF0 ? 2 : 3);
        uint32_t value = lead & (0x7F >> (n + 1));
        size_t i = 0;
        while (i < n && i < input.size() && (static_cast<uint8_t>(input[i]) & 0xC0) == 0x80) {
            value = (value << 6) | (static_cast<uint8_t>(input[i]) & 0x3F);
            ++i;
        }
        input.remove_prefix(i);
        constexpr std::array<uint32_t, 4> minimum = {0, 0x80, 0x800, 0x10000};
        const bool valid = i == n && value >= minimum[n] && value <= 0x10FFFF &&
                           (value < 0xD800 || value > 0xDFFF);
        AppendPreviewCodepoint(&output, valid ? value : 0xFFFD);
    }
    return output;
}

std::string Utf16Preview(std::string_view input) {
    std::string output;
    const bool little_endian = input.starts_with("\xFF\xFE");
    if (little_endian || input.starts_with("\xFE\xFF")) {
        input.remove_prefix(2);
    }
    const auto unit = [little_endian](std::string_view data) {
        const uint8_t first = data[0];
        const uint8_t last = data[1];
        return little_endian ? (last << 8) | first : (first << 8) | last;
    };
    while (input.size() >= 2 && output.size() + 4 <= kPreviewBytes) {
        uint32_t value = unit(input);
        input.remove_prefix(2);
        if (value >= 0xD800 && value <= 0xDBFF && input.size() >= 2) {
            const uint32_t trailing = unit(input);
            if (trailing >= 0xDC00 && trailing <= 0xDFFF) {
                value = 0x10000 + ((value - 0xD800) << 10) + (trailing - 0xDC00);
                input.remove_prefix(2);
            }
        }
        AppendPreviewCodepoint(&output, (value >= 0xD800 && value <= 0xDFFF) ? 0xFFFD : value);
    }
    if (input.size() == 1 && output.size() + 3 <= kPreviewBytes) {
        AppendPreviewCodepoint(&output, 0xFFFD);
    }
    return output;
}

std::string_view Bytes(const uint8_t* data, size_t size) {
    return size == 0 ? std::string_view{}
                     : std::string_view(reinterpret_cast<const char*>(data), size);
}

std::string HexPreview(std::string_view input) {
    constexpr size_t kHexPreviewBytes = 24;
    constexpr char kDigits[] = "0123456789ABCDEF";
    std::string output;
    for (uint8_t value : input.substr(0, kHexPreviewBytes)) {
        if (!output.empty()) {
            output += ' ';
        }
        output += kDigits[value >> 4];
        output += kDigits[value & 0x0F];
    }
    if (input.size() > kHexPreviewBytes) {
        output += " …";
    }
    return output;
}

void DescribeRecord(const pn532_ndef_record_t& record, HiYaKaNdefDetails* details) {
    const uint8_t* text = nullptr;
    size_t text_size = 0;
    bool utf16 = false;
    if (pn532_ndef_extract_text(&record, &text, &text_size, nullptr, 0, &utf16)) {
        details->content_type = "文本";
        details->content =
            utf16 ? Utf16Preview(Bytes(text, text_size)) : Utf8Preview(Bytes(text, text_size));
        return;
    }
    if (pn532_ndef_record_is_uri(&record)) {
        std::array<char, kPreviewBytes + 1> expanded{};
        const size_t uri_size = pn532_ndef_extract_uri(&record, expanded.data(), expanded.size());
        details->content_type = "URI";
        details->content = Utf8Preview({expanded.data(), std::min(uri_size, kPreviewBytes)});
        return;
    }
    if (record.tnf == PN532_NDEF_TNF_ABSOLUTE_URI) {
        details->content_type = "URI";
        details->content = Utf8Preview(Bytes(record.type, record.type_len));
        return;
    }
    details->content_type = Utf8Preview(Bytes(record.type, std::min<uint8_t>(record.type_len, 40)));
    if (details->content_type.empty()) {
        details->content_type = "NDEF";
    }
    const auto payload = Bytes(record.payload, record.payload_len);
    details->content =
        record.tnf == PN532_NDEF_TNF_MEDIA_TYPE && details->content_type.starts_with("text/")
            ? Utf8Preview(payload)
            : HexPreview(payload);
}

void DescribeMessage(const pn532_ndef_message_parsed_t& message, HiYaKaNdefDetails* details) {
    details->record_count = static_cast<uint8_t>(std::min<size_t>(message.record_count, 255));
    if (message.record_count == 1) {
        DescribeRecord(message.records[0], details);
        return;
    }
    details->content_type = "NDEF 记录";
    std::string combined;
    constexpr size_t kMaxPreviewRecords = 4;
    const size_t preview_count = std::min(message.record_count, kMaxPreviewRecords);
    for (size_t i = 0; i < preview_count && combined.size() < kPreviewBytes; ++i) {
        HiYaKaNdefDetails record;
        DescribeRecord(message.records[i], &record);
        if (i != 0) {
            combined += '\n';
        }
        combined += record.content_type + "  " + record.content;
    }
    details->content = Utf8Preview(combined);
}

using TextPayload = std::array<uint8_t, kWritableTextBytes + 3>;

bool BuildText(std::string_view text, pn532_ndef_record_t* record, TextPayload* payload) {
    return !text.empty() && text.size() <= kWritableTextBytes && Utf8Preview(text) == text &&
           pn532_ndef_make_text_record(record, "en", reinterpret_cast<const uint8_t*>(text.data()),
                                       text.size(), false, payload->data(), payload->size());
}

// Recognize the factory-formatted empty layout and allow the component to
// preserve its leading control TLV. Refuse arbitrary or malformed layouts.
bool HasEmptyNdef(std::string_view data) {
    constexpr std::string_view empty_ndef("\x03\x00\xFE", 3);
    if (data.size() >= 5 && (data[0] == 1 || data[0] == 2) && data[1] == 3) {
        data.remove_prefix(5);
    }
    return data.starts_with(empty_ndef);
}

int DynamicLockPage(pn532_nfc_type_t subtype) {
    switch (subtype) {
        case PN532_MIFARE_NTAG213:
            return 0x28;
        case PN532_MIFARE_NTAG215:
            return 0x82;
        case PN532_MIFARE_NTAG216:
            return 0xE2;
        default:
            return 0;
    }
}

// NFC Forum Type 4 mapping version 2.0. The reader may only select and read
// the capability container and the synthetic NDEF file.
constexpr uint16_t kCapabilityFileId = 0xE103;
constexpr uint16_t kNdefFileId = 0xE104;
constexpr uint8_t kType4MaxRead = 64;
constexpr std::array<uint8_t, 15> kCapabilityFile = {
    0x00, 0x0F, 0x20, 0x00, kType4MaxRead,          0x00, 0x3B, 0x04,
    0x06, 0xE1, 0x04, 0x00, kType4NdefFileCapacity, 0x00, 0xFF,
};
constexpr std::array<uint8_t, 7> kNdefAid = {0xD2, 0x76, 0x00, 0x00, 0x85, 0x01, 0x01};

using Type4File = std::array<uint8_t, kType4NdefFileCapacity>;
using Type4Response = std::array<uint8_t, kType4MaxRead + 2>;

struct Type4Selection {
    bool application = false;
    uint16_t file_id = 0;
};

struct Type4Reply {
    const uint8_t* data = nullptr;
    size_t size = 0;
    uint16_t status = 0x9000;
};

Type4Reply HandleType4Command(const pn532_apdu_command_t& apdu, const Type4File& file,
                              Type4Selection* selection) {
    if (apdu.cla != 0) {
        return {.status = 0x6E00};
    }
    if (apdu.ins == 0xA4) {
        if (apdu.p1 == 0x04 && apdu.p2 == 0 && apdu.data_len == kNdefAid.size() &&
            std::equal(kNdefAid.begin(), kNdefAid.end(), apdu.data)) {
            *selection = {.application = true};
            return {};
        }
        if (apdu.p1 != 0 || (apdu.p2 != 0 && apdu.p2 != 0x0C) || apdu.data_len != 2 ||
            !selection->application) {
            return {.status = 0x6A82};
        }
        const uint16_t id = (apdu.data[0] << 8) | apdu.data[1];
        if (id != kCapabilityFileId && id != kNdefFileId) {
            return {.status = 0x6A82};
        }
        selection->file_id = id;
        return {};
    }
    if (apdu.ins == 0xD6) {
        return {.status = 0x6982};  // UPDATE BINARY is never allowed.
    }
    if (apdu.ins != 0xB0) {
        return {.status = 0x6D00};
    }
    if (selection->file_id == 0) {
        return {.status = 0x6986};
    }
    if ((apdu.p1 & 0x80) != 0 || apdu.data_len != 0 || !apdu.has_le || apdu.le > kType4MaxRead) {
        return {.status = 0x6700};
    }
    const size_t offset = (apdu.p1 << 8) | apdu.p2;
    const bool capability = selection->file_id == kCapabilityFileId;
    const size_t file_size = capability ? kCapabilityFile.size() : file.size();
    if (offset >= file_size) {
        return {.status = 0x6B00};
    }
    const auto* data = capability ? kCapabilityFile.data() : file.data();
    return {data + offset, std::min<size_t>(apdu.le, file_size - offset),
            static_cast<uint16_t>(offset + apdu.le <= file_size ? 0x9000 : 0x6282)};
}

HiYaKaNfcEmulationResult RunType4Target(pn532_t* device, const Type4File& file, size_t ndef_size,
                                        const std::atomic_bool& cancelled, int64_t deadline_us) {
    constexpr uint8_t kSetParameters = 0x12;
    constexpr uint8_t kTgInitAsTarget = 0x8C;
    constexpr uint8_t kTgGetData = 0x86;
    constexpr uint8_t kTgSetData = 0x8E;
    // Preserve automatic ATR and RATS, enable ISO/IEC 14443-4 PICC (UM0701 §7.2.9).
    constexpr uint8_t kPiccParameters = 0x34;
    size_t received = 0;
    if (!pn532_execute_command(device, kSetParameters, &kPiccParameters, 1, nullptr, &received,
                               kNdefCommandTimeoutMs) ||
        received != 0) {
        return HiYaKaNfcEmulationResult::kIoError;
    }

    // UM0701 §7.3.14: passive PICC-only, SENS_RES 04 00, NFCID1t (PN532
    // prepends 08), SEL_RES 20. FeliCa/NFCID3t and optional fields stay zero.
    std::array<uint8_t, 37> target{};
    target[0] = 0x05;
    target[1] = 0x04;
    const uint32_t local_id = esp_random();
    target[3] = static_cast<uint8_t>(local_id >> 16);
    target[4] = static_cast<uint8_t>(local_id >> 8);
    target[5] = static_cast<uint8_t>(local_id);
    target[6] = 0x20;

    std::array<uint8_t, PN532_MAX_BUF_SIZE> request{};
    bool activated = false;
    while (!cancelled.load() && esp_timer_get_time() < deadline_us) {
        // On timeout the component sends the UM0701 §6.2.2 abort ACK.
        // Slice the activation wait so cancel can run with no external field.
        const int64_t start_us = esp_timer_get_time();
        const uint16_t wait_ms = std::clamp<int64_t>((deadline_us - start_us) / 1000, 1, 750);
        received = request.size();
        if (pn532_execute_command(device, kTgInitAsTarget, target.data(), target.size(),
                                  request.data(), &received, wait_ms)) {
            if (received < 3 || (request[0] & 0x7F) != 0x08 || request[1] != 0xE0) {
                return HiYaKaNfcEmulationResult::kIoError;
            }
            activated = true;
            break;
        }
        if (esp_timer_get_time() - start_us < wait_ms * 1000) {
            return HiYaKaNfcEmulationResult::kIoError;
        }
    }

    Type4Selection selection;
    std::bitset<kType4NdefFileCapacity> covered;
    size_t sent_ndef_bytes = 0;
    while (activated && !cancelled.load() && esp_timer_get_time() < deadline_us) {
        received = request.size();
        if (!pn532_execute_command(device, kTgGetData, nullptr, 0, request.data(), &received,
                                   250)) {
            break;
        }
        if (received == 0 || request[0] == 0x29) {  // Target released by reader.
            break;
        }
        if (request[0] != 0) {  // Includes unsupported chained requests.
            return HiYaKaNfcEmulationResult::kIoError;
        }
        pn532_apdu_command_t apdu{};
        const auto reply =
            pn532_apdu_parse_command(request.data() + 1, received - 1, &apdu) == ESP_OK
                ? HandleType4Command(apdu, file, &selection)
                : Type4Reply{.status = 0x6700};
        Type4Response response{};
        size_t response_size = 0;
        if (pn532_apdu_build_response(response.data(), response.size(), reply.data, reply.size,
                                      reply.status >> 8, reply.status & 0xFF,
                                      &response_size) != ESP_OK) {
            return HiYaKaNfcEmulationResult::kIoError;
        }
        received = request.size();
        if (!pn532_execute_command(device, kTgSetData, response.data(), response_size,
                                   request.data(), &received, kNdefCommandTimeoutMs) ||
            received != 1 || request[0] != 0) {
            return HiYaKaNfcEmulationResult::kIoError;
        }
        if (selection.file_id == kNdefFileId && apdu.ins == 0xB0 && reply.size > 0) {
            const size_t offset = reply.data - file.data();
            for (size_t i = offset; i < std::min(offset + reply.size, ndef_size); ++i) {
                if (!covered.test(i)) {
                    covered.set(i);
                    ++sent_ndef_bytes;
                }
            }
            if (sent_ndef_bytes == ndef_size) {
                return HiYaKaNfcEmulationResult::kRead;
            }
        }
    }
    return cancelled.load() ? HiYaKaNfcEmulationResult::kCancelled
                            : HiYaKaNfcEmulationResult::kTimeout;
}
}

HiYaKaPn532::HiYaKaPn532(i2c_master_bus_handle_t bus) : bus_handle_(bus) {}

HiYaKaPn532::~HiYaKaPn532() {
    if (device_ != nullptr) {
        pn532_deinit(device_, true);
    } else if (bus_ != nullptr) {
        pn532_bus_destroy(bus_);
    }
}

esp_err_t HiYaKaPn532::Initialize() {
    std::lock_guard lock(command_mutex_);
    if (bus_handle_ == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (device_ != nullptr) {
        return ESP_OK;
    }

    // The PN532 shares I2C0 with the codecs, expander and IMU. IRQ and
    // RES&OFF are not routed to the MCU, so this board must use bounded polling.
    bus_ = pn532_i2c_attach(YAKA_I2C_PORT, YAKA_PN532_I2C_ADDRESS, kNfcClockHz);
    if (bus_ == nullptr) {
        return ESP_FAIL;
    }
    device_ = pn532_init(bus_, GPIO_NUM_NC, GPIO_NUM_NC);
    if (device_ == nullptr) {
        pn532_bus_destroy(bus_);
        bus_ = nullptr;
        return ESP_ERR_NOT_FOUND;
    }

    firmware_version_ = pn532_get_firmware_version(device_);
    if (firmware_version_ == 0 || (firmware_version_ >> 24) != 0x32) {
        pn532_deinit(device_, true);
        device_ = nullptr;
        bus_ = nullptr;
        return ESP_ERR_INVALID_RESPONSE;
    }
    ESP_LOGI(kTag, "ready: IC=0x%02lX version=%lu.%lu support=0x%02lX polling-only scl_hz=%lu",
             static_cast<unsigned long>((firmware_version_ >> 24) & 0xFF),
             static_cast<unsigned long>((firmware_version_ >> 16) & 0xFF),
             static_cast<unsigned long>((firmware_version_ >> 8) & 0xFF),
             static_cast<unsigned long>(firmware_version_ & 0xFF),
             static_cast<unsigned long>(kNfcClockHz));
    return ESP_OK;
}

HiYaKaNfcPollResult HiYaKaPn532::PollIso14443A(HiYaKaNfcTag* tag,
                                                uint16_t timeout_ms) {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr || tag == nullptr || timeout_ms == 0) {
        return HiYaKaNfcPollResult::kInvalidState;
    }
    *tag = {};
    device_->timeout_ms = timeout_ms;
    pn532_poll_status_t status = PN532_POLL_INVALID_ARGUMENT;
    pn532_uids_array_t* targets = pn532_14443_get_all_uids_ex(device_, &status);
    if (targets != nullptr && status == PN532_POLL_FOUND && targets->uids_count > 0) {
        const pn532_uid_t& first = targets->uids[0];
        tag->target_count = targets->uids_count;
        tag->uid_length = static_cast<uint8_t>(
            std::clamp<int>(first.uid_length, 0, static_cast<int>(tag->uid.size())));
        std::copy_n(first.uid, tag->uid_length, tag->uid.begin());
        tag->sak = first.sak;
        tag->atqa = first.atqa;
        tag->target_number = first.tg;
        std::free(targets);
        return HiYaKaNfcPollResult::kFound;
    }
    std::free(targets);
    switch (status) {
        case PN532_POLL_NO_TARGET:
            return HiYaKaNfcPollResult::kNoTarget;
        case PN532_POLL_TIMEOUT:
            return HiYaKaNfcPollResult::kTimeout;
        case PN532_POLL_TRANSPORT_ERROR:
            return HiYaKaNfcPollResult::kTransportError;
        case PN532_POLL_PROTOCOL_ERROR:
            return HiYaKaNfcPollResult::kProtocolError;
        case PN532_POLL_NO_MEMORY:
            return HiYaKaNfcPollResult::kNoMemory;
        case PN532_POLL_INVALID_ARGUMENT:
            return HiYaKaNfcPollResult::kInvalidState;
        case PN532_POLL_FOUND:
            return HiYaKaNfcPollResult::kProtocolError;
    }
    return HiYaKaNfcPollResult::kProtocolError;
}

HiYaKaNdefStatus HiYaKaPn532::ReadNdef(const HiYaKaNfcTag& tag, HiYaKaNdefDetails* details) {
    if (details == nullptr || !IsValidUid(tag)) {
        return HiYaKaNdefStatus::kIoError;
    }
    *details = {};
    auto target = MakeTarget(tag);
    details->card_type = CardType(target);
    if (target.subtype != PN532_MIFARE_ULTRALIGHT) {
        // A Type A UID/SAK alone does not establish a publicly readable NDEF mapping.
        return HiYaKaNdefStatus::kUnsupported;
    }
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNdefStatus::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    bool needs_reselect = false;
    if (tag.uid_length == 7 && tag.uid[0] == 0x04) {
        const auto model = ReadNtagModel(device_, &needs_reselect);
        if (model != PN532_MIFARE_UNKNOWN) {
            target.subtype = model;
            details->card_type = CardType(target);
        }
    }
    if (needs_reselect && !pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    std::array<uint8_t, 16> cc{};
    if (!pn532_14443_block_read(device_, kType2CcPage, cc.data(), cc.size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (cc[0] != kType2Magic) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    if (target.subtype == PN532_MIFARE_ULTRALIGHT) {
        details->card_type = "NFC Type 2";
    }
    if (cc[2] > kType2MaxCcSize) {
        return HiYaKaNdefStatus::kTooLarge;
    }

    pn532_ndef_message_parsed_t* raw = nullptr;
    const auto status = pn532_ndef_read_card_auto(device_, &target, &raw);
    const NdefMessage message(raw, pn532_ndef_free_parsed_message);
    if (status != PN532_NDEF_OK) {
        return MapNdefStatus(status);
    }
    if (!message || message->record_count == 0) {
        return HiYaKaNdefStatus::kEmpty;
    }
    DescribeMessage(*message, details);
    return HiYaKaNdefStatus::kOk;
}

HiYaKaNdefStatus HiYaKaPn532::WriteNdefText(const HiYaKaNfcTag& tag, std::string_view text) {
    if (!IsValidUid(tag) || tag.target_count != 1 || tag.uid_length != 7 || tag.uid[0] != 0x04 ||
        tag.sak != 0x00) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    pn532_ndef_record_t record{};
    TextPayload payload{};
    if (!BuildText(text, &record, &payload)) {
        return text.size() > kWritableTextBytes ? HiYaKaNdefStatus::kTooLarge
                                                : HiYaKaNdefStatus::kUnsupported;
    }
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNdefStatus::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    auto target = MakeTarget(tag);
    if (!pn532_14443_select_by_uid(device_, &target)) {
        return HiYaKaNdefStatus::kIoError;
    }
    bool needs_reselect = false;
    target.subtype = ReadNtagModel(device_, &needs_reselect);
    const int lock_page = DynamicLockPage(target.subtype);
    if (lock_page == 0) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    std::array<uint8_t, 16> cc{};
    std::array<uint8_t, 16> static_lock{};
    std::array<uint8_t, 16> dynamic_lock{};
    if (!pn532_14443_block_read(device_, kType2CcPage, cc.data(), cc.size()) ||
        !pn532_14443_block_read(device_, 2, static_lock.data(), static_lock.size()) ||
        !pn532_14443_block_read(device_, lock_page, dynamic_lock.data(), dynamic_lock.size())) {
        return HiYaKaNdefStatus::kIoError;
    }
    if (cc[0] != kType2Magic || (cc[1] >> 4) != 1 || cc[2] == 0 ||
        cc[2] * 2 > lock_page - kType2FirstPage) {
        return HiYaKaNdefStatus::kUnsupported;
    }
    // Refuse protected or virtualized data before issuing the first WRITE.
    // The dynamic lock page is followed by configuration page 0 with AUTH0.
    if (cc[3] != 0 || static_lock[2] != 0 || static_lock[3] != 0 || dynamic_lock[0] != 0 ||
        dynamic_lock[1] != 0 || (dynamic_lock[2] & 0x3F) != 0 || (dynamic_lock[4] & 0xC0) != 0 ||
        dynamic_lock[7] != 0xFF) {
        return HiYaKaNdefStatus::kReadOnly;
    }
    if (!HasEmptyNdef(Bytes(cc.data() + kType2PageBytes, cc.size() - kType2PageBytes))) {
        return HiYaKaNdefStatus::kOccupied;
    }
    const pn532_ndef_message_t message{&record, 1, 1};
    constexpr int max_pages = (kWritableTextBytes + 6 + 5 + 3 + 3) / kType2PageBytes;
    const auto status = pn532_ndef_write_to_selected_card(device_, &message, kType2FirstPage,
                                                          kType2PageBytes, max_pages);
    if (status != PN532_NDEF_OK) {
        return MapNdefStatus(status);
    }

    pn532_ndef_message_parsed_t* raw = nullptr;
    const auto read_status = pn532_ndef_read_card_auto(device_, &target, &raw);
    const NdefMessage verify(raw, pn532_ndef_free_parsed_message);
    std::array<uint8_t, kWritableTextBytes + 6> encoded{};
    const size_t size = pn532_ndef_encode_message(&message, encoded.data(), encoded.size());
    return read_status == PN532_NDEF_OK && verify && size > 0 && verify->raw_data_len == size &&
                   std::equal(encoded.begin(), encoded.begin() + size, verify->raw_data)
               ? HiYaKaNdefStatus::kOk
               : HiYaKaNdefStatus::kIoError;
}

HiYaKaNfcEmulationResult HiYaKaPn532::EmulateNdefText(std::string_view text,
                                                      const std::atomic_bool& cancelled,
                                                      uint16_t timeout_ms) {
    if (cancelled.load()) {
        return HiYaKaNfcEmulationResult::kCancelled;
    }
    pn532_ndef_record_t record{};
    TextPayload payload{};
    if (!BuildText(text, &record, &payload) || timeout_ms == 0) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    Type4File file{};
    const pn532_ndef_message_t message{&record, 1, 1};
    const size_t size = pn532_ndef_encode_message(&message, file.data() + 2, file.size() - 2);
    if (size == 0) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    file[0] = static_cast<uint8_t>(size >> 8);
    file[1] = static_cast<uint8_t>(size);
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    device_->timeout_ms = kNdefCommandTimeoutMs;
    if (!pn532_set_rf_off(device_)) {
        return HiYaKaNfcEmulationResult::kIoError;
    }
    const int64_t deadline_us = esp_timer_get_time() + 1000 * std::min<uint16_t>(timeout_ms, 8000);
    const auto outcome = RunType4Target(device_, file, size + 2, cancelled, deadline_us);
    // Restore SAM and default reader parameters and verify NFC responds again.
    return pn532_recover(device_) ? outcome : HiYaKaNfcEmulationResult::kIoError;
}

esp_err_t HiYaKaPn532::SetRfOff() {
    std::unique_lock lock(command_mutex_, std::try_to_lock);
    if (!lock.owns_lock() || device_ == nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    return pn532_set_rf_off(device_) ? ESP_OK : ESP_FAIL;
}

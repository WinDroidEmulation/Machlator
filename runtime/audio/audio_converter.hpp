#pragma once

#include <cstdint>

#include "audio_abi.hpp"

// AudioToolbox's AudioConverter: linear PCM of any sample type, rate and channel count to another one, and Microsoft ADPCM
// to linear PCM. Other compressed formats are refused with 'fmt?', as by a Mac that has no decoder for them.

namespace machlator::audio {

class AudioConverter;
struct AudioStreamPacketDescription;

using ConverterInputProc = int32_t (*)(AudioConverter* converter, uint32_t* io_packets, AudioBufferList* io_data,
                                       AudioStreamPacketDescription** out_descriptions, void* user);

int32_t audio_converter_new(const StreamDesc* src, const StreamDesc* dst, AudioConverter** out);
int32_t audio_converter_dispose(AudioConverter* c);
int32_t audio_converter_reset(AudioConverter* c);
int32_t audio_converter_set_property(AudioConverter* c, uint32_t prop, uint32_t size, const void* data);
int32_t audio_converter_get_property_info(AudioConverter* c, uint32_t prop, uint32_t* out_size, uint8_t* out_writable);
int32_t audio_converter_get_property(AudioConverter* c, uint32_t prop, uint32_t* io_size, void* out);
int32_t audio_converter_fill_complex_buffer(AudioConverter* c, ConverterInputProc proc, void* user, uint32_t* io_packets,
                                            AudioBufferList* out, AudioStreamPacketDescription* out_descriptions);
int32_t audio_converter_convert_buffer(AudioConverter* c, uint32_t in_size, const void* in, uint32_t* io_out_size, void* out);
int32_t audio_converter_convert_complex_buffer(AudioConverter* c, uint32_t frames, const AudioBufferList* in,
                                               AudioBufferList* out);

}  // namespace machlator::audio

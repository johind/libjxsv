// SPDX-License-Identifier: Apache-2.0
// Copyright (c) 2026 Jori Hinderfeld

import Cjxsv
import Testing

/// Swift can import the header, call the functions, and read the macros.
@Test func writesAndParsesAPayloadHeader() {
    var header = jxsv_payload_header()
    var bytes = [UInt8](repeating: 0, count: Int(JXSV_PAYLOAD_HEADER_SIZE))
    var parsed = jxsv_payload_header()

    header.transmission_mode = 1
    header.f_counter = 31
    header.p_counter = 2047
    #expect(jxsv_payload_header_serialize(&header, &bytes, bytes.count) == JXSV_STATUS_OK)
    #expect(bytes == [0x87, 0xc0, 0x07, 0xff])
    #expect(jxsv_payload_header_parse(bytes, bytes.count, &parsed) == JXSV_STATUS_OK)
    #expect(parsed.f_counter == 31 && parsed.p_counter == 2047)
}

/// The structures that a caller allocates have initializers, and bit masks are usable.
@Test func readsMediaParameters() {
    let fmtp = Array("packetmode=1;width=1920".utf8CString.dropLast())
    var parameters = jxsv_media_parameters()

    #expect(jxsv_media_parameters_parse(fmtp, fmtp.count, &parameters, nil) == JXSV_STATUS_OK)
    #expect(parameters.present == JXSV_MEDIA_PACKETMODE | JXSV_MEDIA_WIDTH)
    #expect(parameters.width == 1920)
}

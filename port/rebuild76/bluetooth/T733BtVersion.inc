// SPDX-License-Identifier: BSD-2-Clause-Patent
// H4 Command Complete returned by WCN6750 for FC00, subcommand 19.
// The transport accepts one event. Only the four chip version fields
// survive decoding, and only after the header and length are valid.
namespace hci {
struct Version {
    static constexpr unsigned length = 21;
    unsigned product, patch, rom, soc;
    unsigned consumed, error;

    bool accept(uint8_t byte)
    {
        if (error) return false;
        const unsigned pos = consumed++;
        if (pos >= length) error = 1;
        else if (pos == 0 && byte != 4) error = 2;
        else if (pos == 1 && byte != 0x0e) error = 3;
        else if (pos == 2 && byte != length - 3) error = 4;
        else if (pos == 3 && !byte) error = 5;
        else if ((pos == 4 && byte) || (pos == 5 && byte != 0xfc)) error = 6;
        else if (pos == 6 && byte) error = 7;
        else if (pos == 7 && byte != 0x19) error = 8;
        // btqca.c skips one octet between the event and version tuples.
        else if (pos >= 9) {
            if (pos < 13) product |= unsigned(byte) << (8 * (pos - 9));
            else if (pos < 15) patch |= unsigned(byte) << (8 * (pos - 13));
            else if (pos < 17) rom |= unsigned(byte) << (8 * (pos - 15));
            else soc |= unsigned(byte) << (8 * (pos - 17));
        }
        if (consumed == length && !error && (!rom || !soc)) error = 9;
        return !error;
    }

    bool complete() const { return consumed == length && !error; }
};
} // namespace hci

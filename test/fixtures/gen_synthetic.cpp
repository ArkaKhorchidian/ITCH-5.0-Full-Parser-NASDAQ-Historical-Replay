// test/fixtures/gen_synthetic.cpp
// Generator for the synthetic.itch binary test fixture.
//
// This program writes a small but complete ITCH 5.0 file in MoldUDP64 format,
// suitable for unit testing without requiring real NASDAQ data.
//
// Contents:
//   Packet 1 (seq=1): SystemEvent 'S' (start of messages)
//   Packet 2 (seq=2): StockDirectory for AAPL (locate=1)
//   Packet 3 (seq=3): StockDirectory for MSFT (locate=2)
//   Packet 4 (seq=4): AddOrder ref=1 B 100@$150.00 AAPL
//   Packet 5 (seq=5): AddOrder ref=2 B 200@$149.99 AAPL
//   Packet 6 (seq=6): AddOrder ref=3 S 100@$150.01 AAPL
//   Packet 7 (seq=7): AddOrder ref=4 S 200@$150.02 AAPL
//   Packet 8 (seq=8): AddOrder ref=5 S 150@$150.03 MSFT
//   Packet 9 (seq=9): OrderExecuted ref=1 50 shares match=1001
//   Packet 10 (seq=10): OrderDelete ref=2
//   Packet 11 (seq=11): OrderReplace old=3 new=6 100@$150.05
//   Packet 12 (seq=12): SystemEvent 'C' (end of messages)
//
// Run: ./gen_synthetic > test/fixtures/synthetic.itch

#include <cstdint>
#include <cstdio>
#include <cstring>

static void write_be16(uint8_t* p, uint16_t v) {
    p[0] = (v>>8)&0xFF; p[1] = v&0xFF;
}
static void write_be32(uint8_t* p, uint32_t v) {
    p[0]=(v>>24)&0xFF; p[1]=(v>>16)&0xFF; p[2]=(v>>8)&0xFF; p[3]=v&0xFF;
}
static void write_be64(uint8_t* p, uint64_t v) {
    p[0]=(v>>56)&0xFF; p[1]=(v>>48)&0xFF; p[2]=(v>>40)&0xFF; p[3]=(v>>32)&0xFF;
    p[4]=(v>>24)&0xFF; p[5]=(v>>16)&0xFF; p[6]=(v>>8) &0xFF; p[7]=v     &0xFF;
}
static void write_ts(uint8_t* p, uint64_t ns) {
    p[0]=(ns>>40)&0xFF; p[1]=(ns>>32)&0xFF; p[2]=(ns>>24)&0xFF;
    p[3]=(ns>>16)&0xFF; p[4]=(ns>>8) &0xFF; p[5]=ns     &0xFF;
}

// Write a MoldUDP64 packet wrapping a single message to stdout
static void write_packet(uint64_t seq, const uint8_t* msg, uint16_t msg_len) {
    // MoldUDP64 header: 20 bytes
    uint8_t hdr[20];
    memset(hdr, ' ', 10);          // Session = "SYNTHETIC "
    memcpy(hdr, "SYNTHETIC ", 10);
    write_be64(hdr + 10, seq);     // SequenceNumber
    write_be16(hdr + 18, 1);       // MessageCount = 1

    // Message length prefix: 2 bytes
    uint8_t len_prefix[2];
    write_be16(len_prefix, msg_len);

    fwrite(hdr, 1, 20, stdout);
    fwrite(len_prefix, 1, 2, stdout);
    fwrite(msg, 1, msg_len, stdout);
}

int main() {
    uint64_t seq = 1;
    uint64_t ts_base = 34200000000000ULL;  // 9:30 AM

    // --- Packet 1: SystemEvent 'O' (Start of Messages) ---
    {
        uint8_t msg[12] = {};
        msg[0] = 'S';
        write_be16(msg+1, 0);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base);
        msg[11] = 'O';
        write_packet(seq++, msg, 12);
    }

    // --- Packet 2: StockDirectory AAPL, locate=1 ---
    {
        uint8_t msg[39] = {};
        msg[0] = 'R';
        write_be16(msg+1, 1);            // locate=1
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 1000);
        memcpy(msg+11, "AAPL    ", 8);
        msg[19] = 'Q';  // NasdaqGSM
        msg[20] = 'N';  // Normal
        write_be32(msg+21, 100);         // round_lot_size
        msg[25] = 'N';
        msg[26] = 'Q';
        msg[27] = 'S'; msg[28] = 'P';
        msg[29] = 'P';
        msg[30] = 'N'; msg[31] = 'N'; msg[32] = '1';
        msg[33] = 'N';
        write_be32(msg+34, 0);
        msg[38] = 'N';
        write_packet(seq++, msg, 39);
    }

    // --- Packet 3: StockDirectory MSFT, locate=2 ---
    {
        uint8_t msg[39] = {};
        msg[0] = 'R';
        write_be16(msg+1, 2);            // locate=2
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 2000);
        memcpy(msg+11, "MSFT    ", 8);
        msg[19] = 'Q';
        msg[20] = 'N';
        write_be32(msg+21, 100);
        msg[25]='N'; msg[26]='Q'; msg[27]='S'; msg[28]='P';
        msg[29]='P'; msg[30]='N'; msg[31]='N'; msg[32]='1';
        msg[33]='N'; write_be32(msg+34, 0); msg[38]='N';
        write_packet(seq++, msg, 39);
    }

    // --- Packet 4: AddOrder ref=1 B 100@$150.00 AAPL ---
    {
        uint8_t msg[36] = {};
        msg[0] = 'A';
        write_be16(msg+1, 1);            // locate=1 (AAPL)
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 100000000ULL);  // +0.1s
        write_be64(msg+11, 1);           // order_ref=1
        msg[19] = 'B';
        write_be32(msg+20, 100);         // shares=100
        memcpy(msg+24, "AAPL    ", 8);
        write_be32(msg+32, 1500000);     // price=$150.0000
        write_packet(seq++, msg, 36);
    }

    // --- Packet 5: AddOrder ref=2 B 200@$149.99 AAPL ---
    {
        uint8_t msg[36] = {};
        msg[0] = 'A';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 200000000ULL);
        write_be64(msg+11, 2);
        msg[19] = 'B';
        write_be32(msg+20, 200);
        memcpy(msg+24, "AAPL    ", 8);
        write_be32(msg+32, 1499900);     // $149.99
        write_packet(seq++, msg, 36);
    }

    // --- Packet 6: AddOrder ref=3 S 100@$150.01 AAPL ---
    {
        uint8_t msg[36] = {};
        msg[0] = 'A';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 300000000ULL);
        write_be64(msg+11, 3);
        msg[19] = 'S';
        write_be32(msg+20, 100);
        memcpy(msg+24, "AAPL    ", 8);
        write_be32(msg+32, 1500100);     // $150.01
        write_packet(seq++, msg, 36);
    }

    // --- Packet 7: AddOrder ref=4 S 200@$150.02 AAPL ---
    {
        uint8_t msg[36] = {};
        msg[0] = 'A';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 400000000ULL);
        write_be64(msg+11, 4);
        msg[19] = 'S';
        write_be32(msg+20, 200);
        memcpy(msg+24, "AAPL    ", 8);
        write_be32(msg+32, 1500200);
        write_packet(seq++, msg, 36);
    }

    // --- Packet 8: AddOrder ref=5 S 150@$380.00 MSFT ---
    {
        uint8_t msg[36] = {};
        msg[0] = 'A';
        write_be16(msg+1, 2);            // locate=2 (MSFT)
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 500000000ULL);
        write_be64(msg+11, 5);
        msg[19] = 'S';
        write_be32(msg+20, 150);
        memcpy(msg+24, "MSFT    ", 8);
        write_be32(msg+32, 3800000);     // $380.00
        write_packet(seq++, msg, 36);
    }

    // --- Packet 9: OrderExecuted ref=1 50 shares match=1001 ---
    {
        uint8_t msg[31] = {};
        msg[0] = 'E';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 600000000ULL);
        write_be64(msg+11, 1);           // order_ref=1
        write_be32(msg+19, 50);          // executed_shares=50
        write_be64(msg+23, 1001);        // match_number=1001
        write_packet(seq++, msg, 31);
    }

    // --- Packet 10: OrderDelete ref=2 ---
    {
        uint8_t msg[19] = {};
        msg[0] = 'D';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 700000000ULL);
        write_be64(msg+11, 2);           // order_ref=2
        write_packet(seq++, msg, 19);
    }

    // --- Packet 11: OrderReplace old=3 new=6 100@$150.05 ---
    {
        uint8_t msg[35] = {};
        msg[0] = 'U';
        write_be16(msg+1, 1);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 800000000ULL);
        write_be64(msg+11, 3);           // original_order_ref=3
        write_be64(msg+19, 6);           // new_order_ref=6
        write_be32(msg+27, 100);         // shares=100
        write_be32(msg+31, 1500500);     // price=$150.05
        write_packet(seq++, msg, 35);
    }

    // --- Packet 12: SystemEvent 'C' (End of Messages) ---
    {
        uint8_t msg[12] = {};
        msg[0] = 'S';
        write_be16(msg+1, 0);
        write_be16(msg+3, 0);
        write_ts(msg+5, ts_base + 23400000000000ULL);  // ~4pm
        msg[11] = 'C';
        write_packet(seq++, msg, 12);
    }

    return 0;
}

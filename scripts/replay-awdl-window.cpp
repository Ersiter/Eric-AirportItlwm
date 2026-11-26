// Build with c++ -std=c++17 -Iinclude scripts/replay-awdl-window.cpp -o replay-awdl-window
// Inputs are the peer slot length, relative phase and home channel, followed by a capture path.
#include <HAL/ItlAWDLWindow.hpp>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char **argv)
{
    if (argc != 5) {
        std::cerr << "usage: replay-awdl-window slot-us phase-us home-channel snapshot\n";
        return 2;
    }
    const int64_t slotUs = std::stoll(argv[1]);
    const int64_t phaseUs = std::stoll(argv[2]);
    const unsigned home = std::stoul(argv[3]);
    if (slotUs <= 0)
        return 2;
    std::ifstream input(argv[4]);
    std::string line;
    unsigned channels[16] = {};
    while (std::getline(input, line)) {
        constexpr char property[] = "\"AWDLPeerChanSeq\" = \"";
        const auto at = line.find(property);
        if (at == std::string::npos)
            continue;
        std::istringstream sequence(line.substr(at + sizeof(property) - 1));
        for (auto &channel : channels)
            if (!(sequence >> channel) || channel > 255)
                return 2;
        std::cout << "slot,channel,start_us,end_us\n";
        for (int i = 0; i < 16; ++i) {
            const auto result = ItlAWDL::peerWindow(i * slotUs, (i + 1) * slotUs,
                phaseUs, slotUs,
                [&](int64_t t) {
                    const auto k = ItlAWDL::slotFloor(t - phaseUs, slotUs);
                    return channels[(k % 16 + 16) % 16];
                },
                [&](unsigned channel) { return channel != home; });
            if (result.channel)
                std::cout << i << ',' << unsigned(result.channel) << ',' << result.startUs
                          << ',' << result.endUs << '\n';
        }
        return 0;
    }
    std::cerr << "AWDLPeerChanSeq missing from snapshot\n";
    return 2;
}

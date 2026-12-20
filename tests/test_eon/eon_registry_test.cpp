// What the runtime takes out of eON's registry (runtime/engines/eon/eon_registry.hpp).
#include <cstdio>
#include <string>

#include "engines/eon/eon_registry.hpp"

using namespace machlator::engines::eon;

static int g_failed = 0, g_done = 0;
static void check(bool ok, const char* what) {
    ++g_done;
    if (!ok) {
        ++g_failed;
        std::printf("FAILED: %s\n", what);
    }
}

static std::string value(const char* name, const char* data, const char* pad = "\t\t\t") {
    const std::string p = pad;
    return p + "<key>eON_VALUE_" + name + "</key>\n" + p + "<dict>\n" + p + "\t<key>eON_Data</key>\n" + p + "\t<data>\n" + p +
           "\t" + data + "\n" + p + "\t</data>\n" + p + "\t<key>eON_Name</key>\n" + p + "\t<string>x</string>\n" + p +
           "\t<key>eON_Type</key>\n" + p + "\t<integer>1</integer>\n" + p + "</dict>\n";
}

int main() {
    check(base64_bytes("MQAAAA==") == std::string("1\0\0\0", 4), "base64 of \"1\"");
    check(base64_bytes("\n\tMQAu\n\tADAAAAA=\n") == std::string("1\0.\0" "0\0\0\0", 8), "base64 over several lines");
    check(base64_bytes("").empty(), "empty base64");

    const std::string head = "<dict>\n\t\t<key>eON_KEY_settings</key>\n\t\t<dict>\n", tail = "\t\t</dict>\n</dict>\n";
    const std::string other = value("eaxenabled", "MQAAAA=="), off = value("disablesound", "MAAAAA=="), on = value("disablesound", "MQAAAA==");
    std::string was;

    std::string x = head + other + on + other + tail;
    check(take_switched_on(x, "disablesound", &was) == 1 && was == "1", "a switch that is on is taken out");
    check(x == head + other + other + tail, "everything else stays as it was");
    check(take_switched_on(x, "disablesound", &was) == 0, "nothing left to take");

    x = head + off + tail;
    const std::string kept = x;
    check(take_switched_on(x, "disablesound", nullptr) == 0 && x == kept, "a switch that is off stays");

    x = head + value("disablesound", "MQAuADAAAAA=") + on + tail;
    check(take_switched_on(x, "disablesound", &was) == 2 && x == head + tail, "\"1.0\", and two of them");

    x = head + value("disablesound", "MAAuADAAAAA=") + tail;
    check(take_switched_on(x, "disablesound", nullptr) == 0, "\"0.0\" is off");

    x = head + value("disablesound", "YQBiAAAA") + tail;
    check(take_switched_on(x, "disablesound", nullptr) == 0, "a text that is no number stays");

    // Broken or written in another way: never changed.
    for (const std::string& odd : {std::string("<key>eON_VALUE_disablesound</key>"), std::string("<key>eON_VALUE_disablesound</key>\n<dict>"),
                                   std::string("<key>eON_VALUE_disablesound</key><string>1</string></dict>"),
                                   std::string("<key>eON_VALUE_disablesound</key><dict><dict><key>eON_Data</key><data>MQAAAA==</data></dict></dict>"),
                                   std::string("<key>eON_VALUE_disablesound</key><dict><key>eON_Data</key></dict>"), std::string()}) {
        std::string t = odd;
        check(take_switched_on(t, "disablesound", nullptr) == 0 && t == odd, "an unusual list is left alone");
    }
    // Without any white space (a writer of its own).
    x = "<dict><key>eON_VALUE_disablesound</key><dict><key>eON_Data</key><data>MQAAAA==</data></dict></dict>";
    check(take_switched_on(x, "disablesound", nullptr) == 1 && x == "<dict></dict>", "no white space");

    std::printf("eON registry: %d checks, %d failed\n", g_done, g_failed);
    return g_failed ? 1 : 0;
}

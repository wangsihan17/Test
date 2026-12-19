// 数字猎人 · 猜数字游戏
// C++20 控制台游戏。界面使用 UTF-8，项目已启用 /utf-8 编译选项。

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cmath>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace {

bool g_colorEnabled = false;

constexpr std::string_view kRule =
    "────────────────────────────────────────────────────────────";

constexpr const char* kCyan = "\x1b[36m";
constexpr const char* kBoldCyan = "\x1b[1;36m";
constexpr const char* kBoldGreen = "\x1b[1;32m";
constexpr const char* kBoldYellow = "\x1b[1;33m";
constexpr const char* kBoldRed = "\x1b[1;31m";
constexpr const char* kBold = "\x1b[1m";
constexpr const char* kDim = "\x1b[2m";
constexpr const char* kYellow = "\x1b[33m";

struct Difficulty {
    int id;
    std::string_view label;
    int low;
    int high;
    int maxAttempts;
};

constexpr std::array<Difficulty, 3> kDifficulties{{
    {1, "轻松", 1, 50, 8},
    {2, "标准", 1, 100, 7},
    {3, "挑战", 1, 1000, 10},
}};

struct Attempt {
    int value;
    int direction;  // 1: 猜小了，-1: 猜大了，0: 猜中
};

struct SessionStats {
    int rounds = 0;
    int wins = 0;
    int streak = 0;
    int bestStreak = 0;
    std::array<int, 4> bestAttempts{0, 0, 0, 0};
};

enum class RoundOutcome {
    Win,
    Lose,
    Quit,
};

struct ParsedInteger {
    bool ok = false;
    bool overflow = false;
    int value = 0;
};

std::string paint(std::string_view text, std::string_view color) {
    if (!g_colorEnabled) {
        return std::string(text);
    }

    std::string styled;
    styled.reserve(color.size() + text.size() + 4);
    styled.append(color);
    styled.append(text);
    styled.append("\x1b[0m");
    return styled;
}

void initializeConsole() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    SetConsoleTitleW(L"数字猎人 · 猜数字游戏");

    const HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (output != nullptr && output != INVALID_HANDLE_VALUE && GetConsoleMode(output, &mode)) {
        if (SetConsoleMode(output, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING)) {
            g_colorEnabled = true;
        }
    }
#endif
}

void printRule() {
    std::cout << paint(kRule, kCyan) << '\n';
}

void printNotice(std::string_view message) {
    std::cout << "\n  " << paint(message, kYellow) << '\n';
}

std::optional<std::string> readLine(const std::string& prompt) {
    std::cout << prompt << std::flush;

    std::string line;
    if (!std::getline(std::cin, line)) {
        std::cout << '\n';
        return std::nullopt;
    }
    return line;
}

// 去掉首尾空白、统一小写，并把全角数字 ０～９ 转成半角数字。
std::string normalizeInput(std::string_view raw) {
    auto isSpace = [](unsigned char ch) {
        return std::isspace(ch) != 0;
    };

    std::size_t begin = 0;
    std::size_t end = raw.size();
    while (begin < end && isSpace(static_cast<unsigned char>(raw[begin]))) {
        ++begin;
    }
    while (end > begin && isSpace(static_cast<unsigned char>(raw[end - 1]))) {
        --end;
    }

    std::string result;
    result.reserve(end - begin);
    for (std::size_t i = begin; i < end;) {
        const unsigned char current = static_cast<unsigned char>(raw[i]);

        if (current == 0xEF && i + 2 < end) {
            const unsigned char second = static_cast<unsigned char>(raw[i + 1]);
            const unsigned char third = static_cast<unsigned char>(raw[i + 2]);
            if (second == 0xBC && third >= 0x90 && third <= 0x99) {
                result.push_back(static_cast<char>('0' + (third - 0x90)));
                i += 3;
                continue;
            }
        }

        if (current >= 'A' && current <= 'Z') {
            result.push_back(static_cast<char>(current - 'A' + 'a'));
        } else {
            result.push_back(static_cast<char>(current));
        }
        ++i;
    }
    return result;
}

bool isQuitChoice(const std::string& choice) {
    return choice == "q" || choice == "quit" || choice == "exit" || choice == "退出";
}

ParsedInteger parseInteger(std::string_view text) {
    if (text.empty()) {
        return {};
    }
    if (text.front() == '+') {
        text.remove_prefix(1);
    }
    if (text.empty()) {
        return {};
    }

    int value = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    if (result.ec == std::errc::result_out_of_range) {
        return {false, true, 0};
    }
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) {
        return {};
    }
    return {true, false, value};
}

int digitSum(int number) {
    int sum = 0;
    while (number > 0) {
        sum += number % 10;
        number /= 10;
    }
    return sum;
}

std::string proximityFeedback(int guess, int secret, int rangeLow, int rangeHigh) {
    const double span = static_cast<double>(std::max(1, rangeHigh - rangeLow));
    const double distance = static_cast<double>(std::abs(secret - guess));
    const double ratio = distance * 100.0 / span;

    if (ratio <= 3.0) {
        return "就差一点点！";
    }
    if (ratio <= 8.0) {
        return "已经很接近了。";
    }
    if (ratio <= 20.0) {
        return "有点眉目了。";
    }
    return "还差得远，别灰心。";
}

std::string buildClue(int secret, bool parityUnlocked, bool digitUnlocked) {
    std::string clue;
    if (parityUnlocked) {
        clue = (secret % 2 == 0) ? "答案是偶数" : "答案是奇数";
    }
    if (digitUnlocked) {
        if (!clue.empty()) {
            clue += "；";
        }
        clue += "各位数字之和是 " + std::to_string(digitSum(secret));
    }
    clue += "。";
    return clue;
}

void printHistory(const std::vector<Attempt>& history) {
    constexpr int kLineWidth = 58;
    constexpr int kPrefixWidth = 12;  // 两个空格 + “本局记录：”
    constexpr std::string_view kContinuationIndent = "            ";

    std::cout << "  本局记录：";
    int columns = kPrefixWidth;
    bool first = true;

    for (const Attempt& attempt : history) {
        const std::string number = std::to_string(attempt.value);
        const std::string arrow =
            attempt.direction == 0 ? "✓" : (attempt.direction > 0 ? "↑" : "↓");
        const int tokenColumns = static_cast<int>(number.size()) + 1;

        if (first) {
            std::cout << number << arrow;
            columns += tokenColumns;
            first = false;
        } else if (columns + 2 + tokenColumns > kLineWidth) {
            std::cout << '\n' << kContinuationIndent << number << arrow;
            columns = kPrefixWidth + tokenColumns;
        } else {
            std::cout << "  " << number << arrow;
            columns += 2 + tokenColumns;
        }
    }
    std::cout << '\n';
}

void printStats(const SessionStats& stats, const Difficulty& difficulty) {
    std::cout << "  " << paint("本次战绩：", kDim)
              << "已玩 " << stats.rounds << " 局  |  获胜 " << stats.wins
              << " 局  |  当前连胜 " << stats.streak << " 局\n";

    const int best = stats.bestAttempts[static_cast<std::size_t>(difficulty.id)];
    if (best > 0) {
        std::cout << "  " << paint("最佳纪录：", kDim)
                  << paint(difficulty.label, kBoldCyan) << "难度 " << best
                  << " 次猜中  |  最长连胜 " << stats.bestStreak << " 局\n";
    }
}

void printIntro() {
    std::cout << '\n';
    printRule();
    std::cout << "  " << paint("数 字 猎 人", kBoldCyan)
              << paint("   ·   猜数字游戏", kDim) << '\n';
    printRule();
    std::cout << "\n  我心里藏了一个整数，你需要在限定次数内把它找出来。\n"
                 "  每次猜完，我都会告诉你：太大了，还是太小了。\n";
}

void printDifficultyMenu() {
    std::cout << "\n  " << paint("请选择难度：", kBold) << "\n\n";

    for (const Difficulty& difficulty : kDifficulties) {
        std::string range = std::to_string(difficulty.low) + " ~ " +
                            std::to_string(difficulty.high);
        range.append(10 - range.size(), ' ');

        std::cout << "    " << paint(std::to_string(difficulty.id), kBoldYellow) << "  "
                  << paint(difficulty.label, kBoldCyan) << "    " << range
                  << paint(std::to_string(difficulty.maxAttempts), kBoldGreen)
                  << " 次机会\n";
    }

    std::cout << "\n  输入编号开始游戏  ·  输入 q 退出\n";
}

void printRoundHeader(const Difficulty& difficulty) {
    std::cout << '\n';
    printRule();
    std::cout << "  " << paint(difficulty.label, kBoldCyan) << "难度  |  范围 "
              << difficulty.low << " ~ " << difficulty.high << "  |  机会 "
              << difficulty.maxAttempts << " 次\n";
    printRule();
    std::cout << '\n';
}

void printWin(const Difficulty& difficulty, int secret, int used, int remaining,
              const std::vector<Attempt>& history, const SessionStats& stats) {
    const int rating = std::clamp(
        (remaining * 5 + difficulty.maxAttempts - 1) / difficulty.maxAttempts, 1, 5);

    std::string stars;
    for (int i = 0; i < 5; ++i) {
        stars += (i < rating) ? "★" : "☆";
    }

    const char* ratingTitle = "极限翻盘";
    switch (rating) {
        case 5:
            ratingTitle = "天选之子";
            break;
        case 4:
            ratingTitle = "神机妙算";
            break;
        case 3:
            ratingTitle = "稳扎稳打";
            break;
        case 2:
            ratingTitle = "有惊无险";
            break;
        default:
            break;
    }

    std::cout << '\n';
    printRule();
    std::cout << "  "
              << paint("★ 猜中了！答案就是 " + std::to_string(secret) + "。", kBoldGreen)
              << '\n';
    std::cout << "  你用了 " << used << " 次机会，还剩 " << remaining
              << " 次  |  评价：" << paint(stars, kBoldYellow) << "  "
              << paint(ratingTitle, kBold) << "\n\n";

    printHistory(history);
    printStats(stats, difficulty);
    printRule();
}

void printLoss(const Difficulty& difficulty, int secret, int used,
               const std::vector<Attempt>& history, const SessionStats& stats) {
    std::cout << '\n';
    printRule();
    std::cout << "  "
              << paint("× 机会用完了！答案就是 " + std::to_string(secret) + "。", kBoldRed)
              << '\n';
    std::cout << "  这次共猜了 " << used
              << " 次。下次先猜中间数，再不断缩小范围。\n\n";

    printHistory(history);
    printStats(stats, difficulty);
    printRule();
}

void printFarewell(const SessionStats& stats) {
    std::cout << '\n';
    if (stats.rounds > 0) {
        std::cout << "  本次共玩了 " << stats.rounds << " 局，获胜 " << stats.wins
                  << " 局，最长连胜 " << stats.bestStreak << " 局。\n";
    }
    std::cout << "  " << paint("感谢游玩，再见！", kBoldCyan) << "\n\n";
}

std::mt19937 makeRandomEngine() {
    std::random_device device;
    const auto now = static_cast<unsigned int>(
        std::chrono::high_resolution_clock::now().time_since_epoch().count());
    std::seed_seq seed{device(), device(), device(), device(), now};
    return std::mt19937(seed);
}

RoundOutcome playRound(const Difficulty& difficulty, std::mt19937& rng,
                       SessionStats& stats) {
    std::uniform_int_distribution<int> distribution(difficulty.low, difficulty.high);
    const int secret = distribution(rng);

    int low = difficulty.low;
    int high = difficulty.high;
    int remaining = difficulty.maxAttempts;
    int used = 0;
    bool parityUnlocked = false;
    bool digitUnlocked = false;

    std::vector<Attempt> history;
    const std::string inputRange =
        std::to_string(difficulty.low) + " ~ " + std::to_string(difficulty.high);

    printRoundHeader(difficulty);

    while (remaining > 0) {
        int guess = 0;

        while (true) {
            const std::string prompt = "  第 " + std::to_string(used + 1) +
                                       " 次猜测（输入 q 退出）> ";
            const std::optional<std::string> input = readLine(prompt);
            if (!input.has_value()) {
                return RoundOutcome::Quit;
            }

            const std::string answer = normalizeInput(*input);
            if (isQuitChoice(answer)) {
                return RoundOutcome::Quit;
            }
            if (answer.empty()) {
                printNotice("! 没有输入数字，请输入 " + inputRange +
                            " 之间的整数（或输入 q 退出）。");
                continue;
            }

            const ParsedInteger parsed = parseInteger(answer);
            if (!parsed.ok) {
                if (parsed.overflow) {
                    printNotice("! 超出范围啦，请输入 " + inputRange +
                                " 之间的整数（或输入 q 退出）。");
                } else {
                    printNotice("! 这可不是整数哦，请输入 " + inputRange +
                                " 之间的整数（或输入 q 退出）。");
                }
                continue;
            }

            if (parsed.value < difficulty.low || parsed.value > difficulty.high) {
                printNotice("! 超出范围啦，请输入 " + inputRange +
                            " 之间的整数（或输入 q 退出）。");
                continue;
            }

            const bool alreadyGuessed = std::any_of(
                history.begin(), history.end(),
                [parsed](const Attempt& attempt) { return attempt.value == parsed.value; });
            if (alreadyGuessed) {
                printNotice("! " + std::to_string(parsed.value) +
                            " 已经猜过啦，换一个数字试试。");
                continue;
            }

            if (parsed.value < low || parsed.value > high) {
                printNotice("! " + std::to_string(parsed.value) +
                            " 已经被排除了，答案在 " + std::to_string(low) + " ~ " +
                            std::to_string(high) + " 之间。");
                continue;
            }

            guess = parsed.value;
            break;
        }

        ++used;
        --remaining;

        if (guess == secret) {
            history.push_back({guess, 0});
            ++stats.rounds;
            ++stats.wins;
            ++stats.streak;
            stats.bestStreak = std::max(stats.bestStreak, stats.streak);
            int& best = stats.bestAttempts[static_cast<std::size_t>(difficulty.id)];
            if (best == 0 || used < best) {
                best = used;
            }
            printWin(difficulty, secret, used, remaining, history, stats);
            return RoundOutcome::Win;
        }

        const bool tooLow = guess < secret;
        history.push_back({guess, tooLow ? 1 : -1});
        if (tooLow) {
            low = guess + 1;
        } else {
            high = guess - 1;
        }

        std::cout << "\n  "
                  << paint(tooLow ? "太小了 ↑" : "太大了 ↓",
                           tooLow ? kBoldCyan : kBoldYellow)
                  << "  答案比 " << guess << (tooLow ? " 大。" : " 小。") << '\n';
        std::cout << "  "
                  << paint(std::string("距离感：") +
                               proximityFeedback(guess, secret, difficulty.low,
                                                 difficulty.high),
                           kDim)
                  << '\n';

        if (remaining == 0) {
            break;
        }

        bool clueUnlocked = false;
        if (used == 3 && !parityUnlocked) {
            parityUnlocked = true;
            clueUnlocked = true;
        }
        if (used == 5 && !digitUnlocked) {
            digitUnlocked = true;
            clueUnlocked = true;
        }

        const std::string range =
            std::to_string(low) + " ~ " + std::to_string(high);
        const std::string chances =
            std::to_string(remaining) + " / " + std::to_string(difficulty.maxAttempts);
        std::cout << "  " << paint("当前范围：", kDim) << paint(range, kBoldGreen)
                  << paint("   |   ", kDim) << paint("剩余机会：", kDim)
                  << paint(chances, remaining <= 2 ? kBoldRed : kBoldGreen) << '\n';

        if (parityUnlocked || digitUnlocked) {
            std::cout << "  "
                      << paint(clueUnlocked ? "新线索：" : "线索：", kYellow)
                      << paint(buildClue(secret, parityUnlocked, digitUnlocked), kYellow)
                      << '\n';
        }
    }

    ++stats.rounds;
    stats.streak = 0;
    printLoss(difficulty, secret, used, history, stats);
    return RoundOutcome::Lose;
}

}  // namespace

int main() {
    initializeConsole();
    std::ios::sync_with_stdio(false);
    std::cin.tie(nullptr);

    printIntro();
    std::mt19937 rng = makeRandomEngine();
    SessionStats stats;

    while (true) {
        printDifficultyMenu();

        int choice = 0;
        while (choice == 0) {
            const std::optional<std::string> input = readLine("  你的选择 > ");
            if (!input.has_value()) {
                printFarewell(stats);
                return 0;
            }

            const std::string answer = normalizeInput(*input);
            if (isQuitChoice(answer)) {
                printFarewell(stats);
                return 0;
            }
            if (answer == "1" || answer == "2" || answer == "3") {
                choice = answer[0] - '0';
                break;
            }
            printNotice("! 没有这个选项，请输入 1、2、3 或 q。");
        }

        const Difficulty& difficulty =
            kDifficulties[static_cast<std::size_t>(choice - 1)];
        bool sameDifficulty = true;

        while (sameDifficulty) {
            const RoundOutcome outcome = playRound(difficulty, rng, stats);
            if (outcome == RoundOutcome::Quit) {
                printFarewell(stats);
                return 0;
            }

            bool replayDecided = false;
            while (!replayDecided) {
                const std::optional<std::string> input = readLine(
                    "  按 Enter 再来一局，输入 d 更换难度，输入 q 退出 > ");
                if (!input.has_value()) {
                    printFarewell(stats);
                    return 0;
                }

                const std::string answer = normalizeInput(*input);
                if (answer.empty()) {
                    replayDecided = true;
                } else if (isQuitChoice(answer)) {
                    printFarewell(stats);
                    return 0;
                } else if (answer == "d") {
                    sameDifficulty = false;
                    replayDecided = true;
                } else {
                    printNotice(
                        "! 输入无效：按 Enter 再来一局，输入 d 更换难度，输入 q 退出。");
                }
            }
        }
    }
}

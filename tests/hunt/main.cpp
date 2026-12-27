// hunt: looks for faults with random parts. docs/bug-hunt.md
#include "Hunt.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using namespace hunt;
using Clock = std::chrono::steady_clock;

namespace {

struct Job {
    const Check* check = nullptr;
    unsigned seed = 0;
    std::vector<Action> part;
};

Finding runHere(const Job& job, const Options& options) {
    try {
        return job.check->run(job.part, options);
    } catch (const std::exception& e) {
        return {std::string("an exception: ") + e.what(), ""};
    } catch (...) {
        return {"an exception", ""};
    }
}

#ifndef _WIN32
// Each part gets a process of its own, so that a crash or a hang is a find and not the end.
struct Child {
    Job job;
    pid_t pid = -1;
    int pipe = -1;
    std::string text;
};

Child start(const Job& job, const Options& options) {
    Child child;
    child.job = job;
    int ends[2];
    if (::pipe(ends) != 0) return child;
    child.pid = ::fork();
    if (child.pid == 0) {
        ::close(ends[0]);
        ::alarm(static_cast<unsigned>(options.seconds));
        if (std::freopen("/dev/null", "w", stderr) == nullptr) ::_exit(1);
        const Finding found = runHere(job, options);
        const std::string text = found.title + "\n" + found.story;
        for (size_t at = 0; at < text.size();) {
            const ssize_t n = ::write(ends[1], text.data() + at, text.size() - at);
            if (n <= 0) break;
            at += static_cast<size_t>(n);
        }
        ::_exit(0);
    }
    ::close(ends[1]);
    child.pipe = ends[0];
    return child;
}

// Reads what there is. True when the child is done.
bool read(Child& child) {
    char buffer[4096];
    const ssize_t n = ::read(child.pipe, buffer, sizeof(buffer));
    if (n > 0) child.text.append(buffer, static_cast<size_t>(n));
    return n <= 0;
}

Finding finish(Child& child, const Options& options) {
    ::close(child.pipe);
    int status = 0;
    ::waitpid(child.pid, &status, 0);
    if (WIFSIGNALED(status)) {
        if (WTERMSIG(status) == SIGALRM)
            return {"no end after " + std::to_string(options.seconds) + " seconds", ""};
        return {std::string("a crash: ") + ::strsignal(WTERMSIG(status)), ""};
    }
    const size_t line = child.text.find('\n');
    return {child.text.substr(0, line), line == std::string::npos ? "" : child.text.substr(line + 1)};
}

// All of them, at the same time.
std::vector<Finding> runGuarded(const std::vector<Job>& jobs, const Options& options) {
    std::vector<Child> children;
    for (const Job& job : jobs) children.push_back(start(job, options));
    std::vector<Finding> out;
    for (Child& child : children) {
        while (!read(child)) {}
        out.push_back(finish(child, options));
    }
    return out;
}
#else
// No fork here: a crash ends the hunt, and says which part it was.
char g_running[200] = "";
void onCrash(int) {
    std::fputs(g_running, stdout);
    std::fflush(stdout);
    std::_Exit(3);
}
Finding runGuarded(const Job& job, const Options& options) {
    std::snprintf(g_running, sizeof(g_running), "\n### a crash. Again: hunt --check %s --seed %u --show\n",
                  job.check->name.c_str(), job.seed);
    std::signal(SIGSEGV, onCrash);
    std::signal(SIGABRT, onCrash);
    return runHere(job, options);
}
std::vector<Finding> runGuarded(const std::vector<Job>& jobs, const Options& options) {
    std::vector<Finding> out;
    for (const Job& job : jobs) out.push_back(runGuarded(job, options));
    return out;
}
#endif

// Leaves out one action after the other as long as the find stays the same.
void shrink(Job& job, Finding& found, Options options) {
    const auto until = Clock::now() + std::chrono::seconds(20);
    options.seconds = 10;   // a slow one is not a shorter one
    for (bool shorter = true; shorter && Clock::now() < until;) {
        shorter = false;
        std::vector<Job> less(job.part.size(), job);
        for (size_t i = 0; i < less.size(); ++i)
            less[i].part.erase(less[i].part.begin() + static_cast<long>(i));
        std::vector<Finding> again = runGuarded(less, options);
        for (size_t i = 0; i < less.size() && !shorter; ++i) {
            if (again[i].title != found.title) continue;
            job = std::move(less[i]);
            found = std::move(again[i]);
            shorter = true;
        }
    }
}

struct Hunt {
    std::map<std::string, int> seen;
    int parts = 0;

    void take(Job job, Finding found, const Options& options) {
        ++parts;
        if (found.title.empty()) return;
        const std::string title = job.check->name + ": " + found.title;
        if (seen[title]++ > 0) return;
        shrink(job, found, options);
        std::string story = found.story;
        if (story.empty())   // it crashed or did not end
            story = "   " + std::to_string(job.part.size()) + " actions, --show prints them\n";
        std::printf("\n### %s\n%s   again: hunt --check %s --seed %u%s --show\n", title.c_str(),
                    story.c_str(), job.check->name.c_str(), job.seed, options.slow ? " --slow" : "");
        std::fflush(stdout);
    }
};

void help() {
    std::printf(
        "hunt [--minutes N] [--check NAME]... [--seed N] [--jobs N] [--slow]\n"
        "    builds random parts and looks for faults. Without --seed it starts somewhere new.\n"
        "hunt --check NAME --seed N --show\n"
        "    one part again, step by step\n"
        "hunt projects FOLDER [--out FILE] [--against FILE]\n"
        "    the sketches of all projects in a folder, to compare two versions of the app\n\n"
        "The checks:\n");
    for (const Check& check : checks()) std::printf("  %-8s %s\n", check.name.c_str(), check.rule.c_str());
}

int run(const std::vector<std::string>& args) {
    Options options;
    double minutes = 5;
    long seed = -1;
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
    std::vector<const Check*> wanted;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& arg = args[i];
        const bool last = i + 1 == args.size();
        if (arg == "--slow") options.slow = true;
        else if (arg == "--show") options.show = true;
        else if (last) return help(), 2;
        else if (arg == "--minutes") minutes = std::atof(args[++i].c_str());
        else if (arg == "--seed") seed = std::atol(args[++i].c_str());
        else if (arg == "--jobs") jobs = static_cast<unsigned>(std::max(1, std::atoi(args[++i].c_str())));
        else if (arg == "--check") {
            const std::string& name = args[++i];
            const auto it = std::find_if(checks().begin(), checks().end(),
                                         [&](const Check& c) { return c.name == name; });
            if (it == checks().end()) return std::printf("no check %s\n", name.c_str()), help(), 2;
            wanted.push_back(&*it);
        } else return help(), 2;
    }
    if (options.show) {
        if (seed < 0 || wanted.size() != 1) return help(), 2;
        const Finding found = runHere({wanted[0], static_cast<unsigned>(seed),
                                       partFor(static_cast<unsigned>(seed), options.actions)}, options);
        std::printf("\n%s\n%s", found.title.empty() ? "nothing found" : found.title.c_str(), found.story.c_str());
        return found.title.empty() ? 0 : 1;
    }
    if (wanted.empty())
        for (const Check& check : checks()) wanted.push_back(&check);
    unsigned next = seed >= 0 ? static_cast<unsigned>(seed) : std::random_device{}() % 1000000000u;
    std::printf("seeds from %u, %.1f minutes, %u at a time\n", next, minutes, jobs);
    std::fflush(stdout);

    Hunt hunt;
    size_t turn = 0;
    const auto until = Clock::now() + std::chrono::milliseconds(static_cast<long long>(minutes * 60000));
    auto more = [&] {
        Job job{wanted[turn % wanted.size()], next, partFor(next, options.actions)};
        if (++turn % wanted.size() == 0) ++next;
        return job;
    };
#ifndef _WIN32
    std::vector<Child> children;
    while (Clock::now() < until || !children.empty()) {
        if (Clock::now() > until + std::chrono::seconds(10)) {   // time is up, for slow ones too
            for (Child& child : children) {
                ::kill(child.pid, SIGKILL);
                ::close(child.pipe);
                ::waitpid(child.pid, nullptr, 0);
            }
            break;
        }
        while (children.size() < jobs && Clock::now() < until) children.push_back(start(more(), options));
        std::vector<pollfd> wait;
        for (const Child& child : children) wait.push_back({child.pipe, POLLIN, 0});
        ::poll(wait.data(), static_cast<nfds_t>(wait.size()), 1000);
        for (size_t i = wait.size(); i-- > 0;) {
            if (!(wait[i].revents & (POLLIN | POLLHUP | POLLERR)) || !read(children[i])) continue;
            Child done = std::move(children[i]);
            children.erase(children.begin() + static_cast<long>(i));
            Finding found = finish(done, options);
            hunt.take(std::move(done.job), std::move(found), options);
        }
    }
#else
    (void)jobs;
    while (Clock::now() < until) {
        const Job job = more();
        hunt.take(job, runGuarded(job, options), options);
    }
#endif
    std::printf("\n%d parts, %d different finds\n", hunt.parts, static_cast<int>(hunt.seen.size()));
    for (const auto& [title, count] : hunt.seen) std::printf("  %4d x %s\n", count, title.c_str());
    return hunt.seen.empty() ? 0 : 1;
}

} // namespace

int main(int argc, char** argv) {
    const std::vector<std::string> args(argv + 1, argv + argc);
    if (!args.empty() && (args[0] == "--help" || args[0] == "-h")) return help(), 0;
    if (!args.empty() && args[0] == "projects") return projects({args.begin() + 1, args.end()});
    return run(args);
}

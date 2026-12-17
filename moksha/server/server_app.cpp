#include "server_app.h"

#include <cstdlib>
#include <string>

#include "moksha/logging/logging.h"
#include "moksha/shared/file_io/ini/ini_parser.h"
#include "moksha/shared/jobs/job_config.h"
#include "moksha/shared/misc/utils.h"
#include "moksha/shared/net/networking.h"
#include "moksha/shared/platform/exe_path.h"
#include "moksha/shared/time/frame_pacer.h"

int ME::ServerApp::Run(int argc, char** argv, IGameServerListener& inListener) {
    if (!Init(argc, argv, inListener)) {
        Shutdown();
        return 1;
    }
    while (Tick()) {
        Time::WaitForNextFixedStep(time);
    }
    Shutdown();
    return 0;
}

bool ME::ServerApp::Init(int argc, char** argv, IGameServerListener& inListener) {
    listener = &inListener;
    quitRequested = false;

    std::string exePath = Platform::GetExecutablePath(argc > 0 ? argv[0] : nullptr);
    Utils::SetPaths(Utils::MakeExecutableRelativePaths(exePath));

    Time::TimeConfig timeConfig;
    timeConfig.fixedStepFPS = Time::FPS_60;
    time.Init(timeConfig);
    timers.Init(timeConfig.fixedStepFPS);
    timersStarted = true;

    INIMap iniMap = INIParser::Load();
    const std::string portStr = iniMap["settings"]["port"];
    const uint16_t port =
        portStr.empty() ? DEFAULT_GAME_SERVER_PORT : static_cast<uint16_t>(std::atoi(portStr.c_str()));

    // [jobs]: servers may share a host, so frame workers default to 0 (all inline); background jobs get a thread.
    int32_t jobWorkers = 0;
    uint32_t backgroundJobWorkers = 1;
    const std::string workersStr = iniMap["jobs"]["workers"];
    if (!workersStr.empty() && !Jobs::ParseJobWorkerCount(workersStr, jobWorkers)) {
        LogWarning("settings.ini: ignoring [jobs] workers=", workersStr);
    }
    const std::string backgroundStr = iniMap["jobs"]["backgroundWorkers"];
    if (!backgroundStr.empty() && !Jobs::ParseBackgroundJobWorkerCount(backgroundStr, backgroundJobWorkers)) {
        LogWarning("settings.ini: ignoring [jobs] backgroundWorkers=", backgroundStr);
    }
    if (!jobs.Init(Jobs::MakeJobSystemSettings(jobWorkers, backgroundJobWorkers))) {
        return false;
    }
    jobsStarted = true;
    LogInfo("Jobs: ", jobs.GetWorkerCount(), " workers, ", jobs.GetBackgroundWorkerCount(), " background workers.");

    // Once per process, before any socket is created.
    if (!Net::InitNetworking()) {
        return false;
    }
    networkingStarted = true;

    if (!gameServer.Init(port, listener)) {
        return false;
    }
    serverStarted = true;

    listener->OnStart(*this);
    return true;
}

bool ME::ServerApp::Tick() {
    time.BeginFrame();

    const int steps = time.GetPendingFixedSteps();
    for (int i = 0; i < steps; ++i) {
        const double fixedDeltaTime = time.GetFixedDeltaTime();

        // First in the step, so timers scheduled during step N fire at the start of step N+1.
        timers.Tick(fixedDeltaTime);
        gameServer.Update(fixedDeltaTime);
    }
    return !quitRequested;
}

void ME::ServerApp::Shutdown() {
    if (serverStarted) {
        listener->OnEnd();
        gameServer.End();
        serverStarted = false;
    }
    // After the game's own cleanup, so it can still clear its handles; drops any it left behind.
    if (timersStarted) {
        timers.End();
        timersStarted = false;
    }
    // After the game's own cleanup, so it can still run and wait on jobs.
    if (jobsStarted) {
        jobs.End();
        jobsStarted = false;
    }
    if (networkingStarted) {
        Net::ShutdownNetworking();
        networkingStarted = false;
    }
    time.End();
    listener = nullptr;
}

void ME::ServerApp::RequestQuit() {
    quitRequested = true;
}

ME::GameServer& ME::ServerApp::GetGameServer() {
    return gameServer;
}

ME::Time::TimerManager& ME::ServerApp::GetTimers() {
    return timers;
}

ME::Jobs::JobSystem& ME::ServerApp::GetJobs() {
    return jobs;
}

const ME::Time::TimeManager& ME::ServerApp::GetTime() const {
    return time;
}

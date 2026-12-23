//
//  process.hpp
//  Minimal process-launching helpers.
//

#ifndef OBOE_PROCESS_HPP
#define OBOE_PROCESS_HPP

#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace util {

inline std::filesystem::path search_path(const std::filesystem::path& name, const std::vector<std::filesystem::path>& dirs) {
	for(const auto& dir : dirs) {
		auto candidate = dir / name;
		if(std::filesystem::exists(candidate)) return candidate;
	}
	return {};
}

inline bool launch_detached(const std::filesystem::path& executable, const std::vector<std::string>& args) {
#ifdef _WIN32
	std::string command = "\"" + executable.string() + "\"";
	for(const auto& arg : args) {
		command += " \"";
		for(char c : arg) {
			if(c == '"') command += '\\';
			command += c;
		}
		command += '"';
	}
	STARTUPINFOA startup{};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION process{};
	BOOL ok = CreateProcessA(
		executable.string().c_str(),
		command.data(),
		nullptr, nullptr, TRUE,
		CREATE_NEW_PROCESS_GROUP,
		nullptr, nullptr,
		&startup, &process);
	if(!ok) return false;
	CloseHandle(process.hThread);
	CloseHandle(process.hProcess);
	return true;
#else
	std::vector<char*> argv;
	argv.reserve(args.size() + 2);
	argv.push_back(const_cast<char*>(executable.c_str()));
	for(const auto& arg : args) {
		argv.push_back(const_cast<char*>(arg.c_str()));
	}
	argv.push_back(nullptr);

	pid_t pid = 0;
	int rc = posix_spawn(&pid, executable.c_str(), nullptr, nullptr, argv.data(), environ);
	if(rc != 0) return false;
	// The game is long-running; reap it opportunistically if it has already exited.
	waitpid(pid, nullptr, WNOHANG);
	return true;
#endif
}

} // namespace util

#endif

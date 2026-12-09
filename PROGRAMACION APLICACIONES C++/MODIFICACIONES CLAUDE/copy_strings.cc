// Objetivo general. Crear un programa copystrings que copia un archivo de origen en uno de destino y, de
// forma simultánea o encadenada, extrae las cadenas imprimibles de longitud mínima 6 mediante el comando
// externo strings -6 en un archivo adicional con extensión .str

// ./copy_strings ORIGEN DESTINO

#include <iostream>
#include <format>
#include <expected>
#include <system_error>
#include <utility>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <sys/wait.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <stop_token>

// 1. Estructuras

struct Options {
    std::string src_path;
    std::string dest_path;
}
// 2. Linea de comandos

void format_usage(const std::string prog_name) {
    std::cerr << std::format("uso: {} ORIGEN DESTINO", prog_name);
}

bool check_args(int argc, char* argv[]) {
    if(argc != 3) {
        format_usage(argv[0]);
        return false;
    }
    return true;
}

// 3. Sistema de archivos

bool is_regular_file(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISREG(st.st_mode);
}

bool are_same_file(const std::string& src, const std::string& dest) {
    struct stat src_st{};
    struct stat dest_st{};
    if(stat(src.c_str(), &src_st) == -1 || stat(dest.c_str(), &dest_st) == -1) return false;
    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
}

std::optional<std::string> find_command(std::string_view command) {
    if(command.empty()) return std::nullopt;

    const char* path_env = std::getenv("PATH");
    if(path_env == nullptr) return std::nullopt;

    std::string_view path_view(path_env);
    std::size_t start = 0;

    while(start <= path_view.size()) {
        std::size_t end = path_view.find(':', start);
        std::string_view dir = (end == std::string_view::npos) ? path_view.substr(start) : path_view.substr(start, end - start);

        if(!dir.empty()) {
            std::filesystem::path candidate{dir};
            candidate /= command;
            std::string candidate_str = candidate.string();
            if(access(candidate_str.c_str(), X_OK) == 0) return candidate_str;
        }
        if(end == std::string_view::npos) break;
        start = end + 1;
    }
    return std::nullopt;
}

// 4. Bloqueo de señales.

std::expected<void, std::system_error> block_signals() {
    sigset_t signal_set;
    sigemptyset(&signal_set);
    sigaddset(&signal_set, SIGINT);
    sigaddset(&signal_set, SIGPIPE);

    int error = pthread_sigmask(SIG_BLOCK, &signal_set, nullptr);
    if(error != 0) return std::unexpected(std::system_error(error, std::system_category(), "error al bloquear señales."));
    return {};
}

// 5. Funcion de copia

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, std::atomic<bool> png_flag, std::stop_token stop_token,
mode_t dest_perms = 0644) {

    bool primera_iter = true;

    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno(std::format("error al abrir el archivo {}", src_path));
    }

    int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("error al abrir el archivo {}", dest_path));
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 128*1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        if(stop_token.stop_requested()) {
            close(src_fd);
            close(dest_fd);
            unlink(dest_path.c_str());
            return std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia cancelada."));
        }

        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer de origen {}", src_path));
            close(src_fd);
            close(dest_fd);
            return error;
        }

        if(bytes_to_read == 0) break; // EOF

        if(primera_iter) {
            primera_iter = false;
            if(bytes_to_read < 3 || buffer[0] != 137 || buffer[1] != 80 || buffer[2] != 78) {
                png_flag.store(false);
            }
        }

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);


        std::cout << std::format("copy_file: read {} sum={}",bytes_to_write, sum)

        while(total_written < bytes_to_write) {
            ssize_t written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno(std::format("error al escribir en destino {}", dest_path));
                close(src_fd);
                close(dest_fd);
                return error;
            }
            total_written += static_cast<std::size_t>(written);
        }
    }

    if(primera_iter) png_flag.store(false);

    close(src_fd);
    close(dest_fd);
    return {};
}

std::expected<void, std::system_error> copy_strings(const std::string& src_path, const std::string& dest_path, const std::string& cmd_path, std::stop_token stop_token) {

    const std::string dest_path_str = dest_path + ".str";

    // BLOQUE 1
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno(std::format("error al abrir {}", src_path));
    }

    int pipe_fds[2];
    if(pipe(pipe_fds) == -1) {
        auto error = system_error_from_errno("error al abrir la tuberia.");
        close(src_fd);
        return error;
    }

    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear al proceso hijo.");
        close(src_fd);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return error;
    }

    // BLOQUE 2
    if(pid == 0) {
        close(src_fd);
        close(pipe_fds[1]);

        if(dup2(pipe_fds[0], STDIN_FILENO)) {
            close(pipe_fds[0]);
            _exit(125);
        }
        close(pipe_fds[0]);

        int dest_fd = open(dest_path_str.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if(dest_fd == -1) _exit(125);

        if(dup2(dest_fd, STDOUT_FILENO)) {
            close(dest_fd);
            _exit(125);
        }
        close(dest_fd);

        sigset_t empty_set;
        sigemptyset(&empty_set);
        sigprocmask(SIG_SETMASK, &empty_set, nullptr);

        char arg0[] = "strings";
        char arg1[] = "-6";
        char* const args[] = {arg0, arg1, nullptr};

        execv(cmd_path.c_str(), args);

        if(errno == ENOENT) _exit(127);
        if(errno == ENOEXEC || errno == EACCES) _exit(126);
        _exit(125);
    }

    // BLOQUE 3
    close(pipe_fds[0]);
    constexpr std::size_t buffer_size = 128 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);
    std::optional<std::system_error> io_error;

    while(true) {
        if(stop_token.stop_requested()) {
            io_error = std::system_error(ECANCELED, std::system_category(), "filtrado cancelado.");
            break;
        }
        size_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            io_error = std::system_error(ECANCELED, std::system_category(), "error al leer del origen");
            break;
        }

        if(bytes_to_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);


        std::cout << std::format("copy_file: read {} sum={}",bytes_to_write, sum)

        while(total_written < bytes_to_write) {
            ssize_t written = write(pipe_fds[1], buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                io_error = std::system_error(ECANCELED, std::system_category(), "error al escribir en tuberia.");
                break;
            }
            total_written += static_cast<std::size_t>(written);
        }
        if(io_error.has_value()) break;
    }

    close(src_fd);
    close(pipe_fds[1]);

    // BLOQUE 4

    int status = 0;
    while(waitpid(pid, &status, 0) == -1) {
        if(errno == EINTR) continue;
        return system_error_from_errno("error al esperar al proceso hijo.");
    }
    if(io_error.has_value()) return std::unexpected(*io_error);

    if(WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if(exit_code == 0) return {};
        if(exit_code == 127) return std::unexpected(std::system_error(ENOENT, std::system_category(), "el comando 'strings' no se ha encontrado"));
        if(exit_code == 126) return std::unexpected(std::system_error(EACCES, std::system_category(), "el comando 'strings' no se puede ejecutar"));
        if(exit_code == 125) return std::unexpected(std::system_error(EIO, std::system_category(), "error al preparar la ejecucion del comando."));
        std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando 'strings' acabo con el codigo {}", exit_code)));
    }

    if(WIFSIGNALED(status)) {
        return std::unexpected(std::system_error(EIO, std::system_category(), "el comando 'strings' termino por la señal {}", WTERMSIG(status)));
    }

    return std::unexpected(std::system_error(EIO, std::system_category(), "el proceso hijo termino de forma inesperada"));
}

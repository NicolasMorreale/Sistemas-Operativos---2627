/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 07/12/2026
*/

#include "filter_copy.h"
#include <expected>
#include <system_error>
#include <string>
#include <format>
#include <iostream>
#include <utility> // std::move(), std::unreachable()
#include <signal.h>
#include <unistd.h> // getopt(), read(), write(), pipe(), fork()
#include <sys/stat.h>
#include <optional>
#include <cstdlib> // std::getenv()
#include <filesystem>
#include <fcntl.h> // open()
#include <vector>
#include <cstdint> // std::uint8_t
#include <cstddef> // std::size_t

// 1. Manejo de errores y bloqueo de señales.

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}

std::expected<void, std::system_error> block_sigpipe() {
    sigset_t mask{};
    sigemptyset(&mask);
    sigaddset(&mask, SIGPIPE);

    if(sigprocmask(SIG_BLOCK, &mask, nullptr) == -1) {
        return system_error_from_errno("error al bloquear la señal SIGPIPE.\n");
    }
    return {};
}

// 2. Procesamiento de argumentos de la linea de comandos.

void format_usage(const std::string& prog_name) {
    std::cerr << std::format("filter_copy: uso: {} [-c | -u | -w] ORIGEN DESTINO", prog_name);
}

std::expected<Options, ParseArgsErrors> parse_arguments(int argc, char* argv[]) {
    Options options;
    for(int opt; (opt = getopt(argc, argv, ":cuw")) != -1;) {
        switch(opt) {
            case 'c':
                if(options.filter != FilterType::NONE) return std::unexpected(ParseArgsErrors::multiple_filter_options);
                options.filter = FilterType::CAT;
                break;
            case 'u':
                if(options.filter != FilterType::NONE) return std::unexpected(ParseArgsErrors::multiple_filter_options);
                options.filter = FilterType::SORT;
                break;
            case 'w': 
                if(options.filter != FilterType::NONE) return std::unexpected(ParseArgsErrors::multiple_filter_options);
                options.filter = FilterType::WC;
            case '?':
            default:
                return std::unexpected(ParseArgsErrors::unknown_option);
        }
    }
    int pos = argc - optind;
    if(pos < 2) return std::unexpected(ParseArgsErrors::missing_arguments);
    if(pos > 2) return std::unexpected(ParseArgsErrors::too_many_arguments);

    options.src_path = argv[optind];
    options.dest_path = argv[optind+1];
    return options;
}

// 3. Consultas al sistema de archivos.

bool is_regular_file(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISREG(st.st_mode);
}

bool is_directory(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISDIR(st.st_mode);
}

bool is_same_file(const std::string& src_path, const std::string& dest_path) {
    struct stat src_st{};
    struct stat dest_st{};
    if(stat(src_path.c_str(), &src_st) == -1 || stat(dest_path.c_str(), &dest_st) == -1) return false;
    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
}

// 4. Manipulacion de variable de entorno.

std::optional<std::string> get_variable_ent(const std::string& name) {
    const char* value = std::getenv(name);
    if(!value) return std::nullopt;
    return std::string{value};
}

// 5. Comandos y extensiones.

std::string get_filter_command(FilterType filter) {
    switch(filter) {
        case FilterType::CAT: return "cat";
        case FilterType::SORT: return "sort";
        case FilterType::WC: return "wc";
        case FilterType::NONE: return "";
    }
    std::unreachable();
}

std::string get_filter_extension(FilterType filter) {
    switch(filter) {
        case FilterType::CAT: return ".cat";
        case FilterType::SORT: return ".srt";
        case FilterType::WC: return ".wc";
        case FilterType::NONE: return "";
    }
    std::unreachable();
}

std::optional<std::string> find_command(std::string_view command) {
    if(command.empty()) return std::nullopt;

    auto path_env = get_variable_ent("PATH");
    if(!path_env.has_value()) return std::nullopt;

    std::string_view path_view{path_env.value()};
    std::size_t start = 0;

    while(true) {
        std::size_t end = path_view.find(":", start);
        std::string_view dir = (end == std::string_view::npos) ? path_view.substr(start) : path_view.substr(start, end - start);

        std::filesystem::path candidate{dir.empty() ? "." : dir};
        candidate /= command;
        std::string candidate_str = candidate.string();
        
        if(acces(candidate_str.c_str(), X_OK) == 0) return candidate_str;
        if(end == std::string_view::npos) break;
        start = end + 1;
    }
    return std::nullopt;
}

// 6. Funcion de copia.

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms) {
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir el archivo origen {}\n", src_path));

    int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("error al abrir el fichero de destino {}\n", dest_path));
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 64 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer el archivo origen {}\n", src_path));
            close(src_fd);
            close(dest_fd);
            return error;
        }

        if(bytes_to_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);
        
        while(total_written < bytes_to_write) {
            ssize_t written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno(std::format("error al escribir en el archivo destino {}\n", dest_path));
                close(src_fd);
                close(dest_fd);
                return error;
            }
            total_written += static_cast<std::size_t>(written);
        }
    }
    close(src_fd);
    close(dest_fd);
    return {};
}

// 7. Funcion de copia filtrada.

std::expected<void, std::system_error> copy_file_filtered(const std::string& src_path, const std::string& dest_path, 
const std::string& command_path, mode_t dest_perms) {

    // BLOQUE 1: Abrir ORIGEN, crear tuberia anonima y crear proceso hijo.
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir origen {}\n", src_path));

    int pipe_fds[2];
    if(pipe(pipe_fds) == -1) {
        auto error = system_error_from_errno("error al crear la tuberia anonima.\n");
        close(src_fd);
        return error;
    }

    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear el proceso hijo.\n");
        close(src_fd);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return error;
    }

    // BLOQUE 2: Codigo del proceso hijo.
    if(pid == 0) {
        close(pipe_fds[1]);
        close(src_fd);

        sigset_t empty_set;
        sigemptyset(&empty_set);
        if(sigprocmask(SIG_SETMASK, &empty_set, nullptr) == -1) _exit(125);

        if(dup2(pipe_fds[0], STDIN_FILENO) == -1) _exit(125);
        close(pipe_fds[0]);

        int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
        if(dest_fd == -1) _exit(125);

        if(dup2(dest_fd, STDOUT_FILENO) == -1) _exit(125);
        close(dest_fd);

        char* args[] = {const_cast<char*>(command_path.c_str()), nullptr};
        execv(command_path.c_str(), args);

        if(errno == EACCES || errno ==  ENOEXEC) _exit(126);
        if(errno == ENOENT) _exit(127);
        _exit(125);
    }

    // BLOQUE 3: Codigo del proceso padre.
    close(pipe_fds[0]);
    constexpr std::size_t buffer_size = 64 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);
    std::optional<std::unexpected<std::system_error>> io_error;

    while(true) {
        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            io_error = system_error_from_errno(std::format("error al leer el archivo origen {}\n", src_path));
            break;
        }
        if(bytes_to_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);
        while(total_written < bytes_to_write) {
            ssize_t written = write(pipe_fds[1], buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                io_error = system_error_from_errno("error al escribir en la tuberia.\n");
                break;
            }
            total_written += static_cast<std::size_t>(written);
        }
        if(io_error.has_value()) break;
    }

    close(src_fd);
    close(pipe_fds[1]);

    // BLOQUE 4: Interpretar el resultado de como termino el proceso hijo.
    int status = 0;
    while(waitpid(pid, &status, 0) == -1) {
        if(errno != EINTR) {
            if(io_error.has_value()) {
                return *io_error;
            }
            return system_error_from_errno("error al esperar al proceso hijo.\n");
        }
    }

    if(io_error.has_value()) return *io_error;

    // Si termino por codigo de error.
    if(WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if(exit_code == 0) return {}; 
        if(exit_code == 127) return std::unexpected(std::system_error(ENOENT, std::system_category(), std::format("no se encontro el comando '{}'", command_path)));
        if(exit_code == 126) return std::unexpected(std::system_error(EACCES, std::system_category(), std::format("no se pudo ejecutar el comando '{}'", command_path)));
        if(exit_code == 125) return std::unexpected(std::system_error(EIO, std::system_category(), std::format("error al preparar la ejecucion de '{}'", command_path)));
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino con codigo {}", command_path, exit_code)));
    }

    // Si una señal lo termino.
    if(WIFSIGNALED(status)) {
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino por la señal {}", command_path, WTERMSIG(status))));
    }

    // En otro caso desconocido.
    return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino de forma inesperada.", command_path)));
}
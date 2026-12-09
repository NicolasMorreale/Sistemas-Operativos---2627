// Objetivo general. 
// Crear un programa copy_case que copia un archivo,
//  con la opción de transformar su contenido a mayúsculas o minúsculas usando el comando externo tr:

// ./copy_case [-u | -l] ORIGEN DESTINO
//• Sin opción: copia normal de ORIGEN en DESTINO.
//• -u: el contenido se pasa por tr a-z A-Z y el resultado se guarda en DESTINO con la extensión .upper.
//• -l: el contenido se pasa por tr A-Z a-z y el resultado se guarda en DESTINO con la extensión .lower.
//• Las opciones son mutuamente excluyentes. Si DESTINO es un directorio, la copia se hace dentro de él con el nombre de ORIGEN (la extensión se añade al final de la ruta resultante).

#include <iostream>
#include <format>
#include <string>
#include <optional>
#include <system_error>
#include <exception>
#include <utility>
#include <expected>
#include <signal.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <sys/types.h>
#include <unistd.h>
#include <cstdint>
#include <cstdlib>
#include <cstddef>
#include <string_view>
#include <filesystem>
#include <vector>
#include <sys/wait.h>

// 1. Estructuras y procesamiento de la linea de comandos.

enum class FilterType {
    UPPER,
    LOWER,
    NONE
}

struct Options {
    std::string src_path;
    std::string dest_path;
    FilterType filtro = FilterType::NONE;
}

enum class ParseArgsError {
    unknown_option,
    missing_arguments,
    too_many_arguments,
    conflicting_options
}

void format_usage(const std::string& prog_name) {
    std::cerr << std::format("uso: {} [-u | -l] ORIGEN DESTINO", prog_name);
}

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]) {
    Options options;
    for(int opt; (opt = std::getopt(argc, argv, ":ul")) != -1;) {
        switch(opt) {
            case 'u':
                if(options.filtro != FilterType::NONE) return std::unexpected(ParseArgsError::conflicting_options);
                options.filtro = FilterType::UPPER;
                break;
            case 'l':
                if(options.filtro != FilterType::NONE) return std::unexpected(ParseArgsError::conflicting_options);
                options.filtro = FilterType::LOWER;
                break;
            case '?'
            default:
                return std::unexpected(ParseArgsError::unknown_option);
        }
    }
    int remaining = argc - optind;
    if(remaining > 2) return std::unexpected(ParseArgsError::too_many_arguments);
    if(remaining < 2) return std::unexpected(ParseArgsError::missing_arguments);
    options.src_path = argv[optind];
    options.dest_path = argv[optind+1];
    return options;
}

// 2. Gestion de errores

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}

// 3. Variable de entorno

std::optional<std::string> get_env_variable(const std::string& name) {
    char* value = std::getenv(name.c_str());
    if(value != nullptr) return std::string(value);
    return std::nullopt;
}

// 4. Bloqueo de señales

std::expected<void, std::system_error> block_sigpipe() {
    sigset_t signal_set;
    sigemptyset(&signal_set);
    sigaddset(&signal_set, SIGPIPE);
    if(sigprocmask(SIG_BLOCK, &signal_set, nullptr) == -1) return system_error_from_errno("error al bloquear SIGPIPE.");
    return {};
}

// 5. Consultas al sistema de archivos

bool is_reg_file(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISREG(st.st_mode);
}

bool are_same_file(const std::string& src_path, const std::string& dest_path) {
    struct stat src_st{};
    struct stat dest_st{};

    if(stat(src_path.c_str(), &src_st) == -1 || stat(dest_path.c_str(), &dest_st) == -1) return false;
    return (src_st.st_dev == dest_path.st_dev) && (src_st.st_ino == dest_st.st_ino);
}

bool is_directory(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISDIR(st.st_mode);
}

std::string make_dest_path(const std::string& src_path, const std::string& base_dest) {
    if(is_directory(base_dest)) {
        std::filesystem::path src{src_path};
        std::filesystem::path dst{base_dest};
        dst /= src.filename()
        return dst.string();
    }
    return base_dest;
}

// 6. Funcion de copia

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms = 0644) {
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

    constexpr std::size_t buffer_size = 256;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer de origen {}", src_path));
            close(src_fd);
            close(dest_fd);
            return error;
        }

        
        
        if(bytes_to_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);

        int sum = 0;
        for(std::size_t i = 0; i < bytes_to_write; ++i) {
            sum += buffer[i];
        }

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
            std::cout << std::format("copy_file: write {}", bytes_to_write);
        }
    }

    close(src_fd);
    close(dest_fd);
    return {};
}

// 7. Funcion para buscar el comando en PATH.

std::optional<std::string> find_command(const std::string& command) {
    if(command.empty()) return std::nullopt;

    auto path_env = get_env_variable("PATH");
    if(!path_env.has_value()) {
        std::cerr << std::format("error la variable de entorno PATH no esta definida.");
        return std::nullopt;
    }

    std::string_view path_view{path_env.value()};
    std::size_t start = 0;

    while(true) {
        std::size_t end = path_view.find(':', start);
        std::string_view dir = (end == std::string_view::npos) ? path_view.substr(start) : path_view.substr(start, end - start);

        if(!dir.empty()) {
            std::filesystem:path candidate{dir};
            candidate /= command;
            std::string candidate_str = candidate.string();
            if(access(candidate_str.c_str(), X_OK) == 0) return candidate_str;
        }

        if(end == std::string_view::npos) break;
        start = end + 1;
    }
    return std::nullopt;
}

// 8. Funciones para usar el comando tr

std::string get_filter_extension(FilterType filter) {
    if(filter == FilterType::UPPER) return ".upper";
    if(filter == FilterType::LOWER) return ".lower";
    return "";
}

std::vector<std::string> get_filter_arguments(FilterType filter) {
    if(filter == FilterType::UPPER) return {a-z, A-Z};
    if(filter == FilterType::LOWER) return {A-Z, a-z};
    return {};
}

std::string get_filter_command(FilterType filter) {
    if(filter == FilterType::UPPER || filter == FilterType::LOWER) return "tr";
    return "";
}

// 9. Funcion de copia aplicando el filtro

std::expected<void, std::system_error> copy_file_filtered(const std::string& src_path, const std::string& dest_path,
const std::string& filter_path, const std::vector<std::string>& filter_args, mode_t dest_perms = 0644) {

    // BLOQUE 1: Abrir ORIGEN, tuberia anonima y crear proceso hijo.
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir el archivo origen {}", src_path));

    int pipe_fds[2];
    if(pipe(pipe_fds) == -1) {
        auto error = system_error_from_errno("errror al crear la tuberia con pipe().");
        close(src_fd);
        return error;
    }

    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear al proceso hijo con fork().");
        close(src_fd);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return error;
    }

    // BLOQUE 2: Codigo del proceso hijo.
    if(pid == 0) {
        close(pipe_fds[1]);
        close(src_fd);

        // Redirigir entrada estandar
        if(dup2(pipe_fds[0], STDIN_FILENO) == -1) _exit(125);
        close(pipe_fds[0]);

        int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
        if(dest_fd == -1) _exit(125);

        // Redirgir salida estandar
        if(dup2(dest_fd, STDOUT_FILENO) == -1) _exit(125);
        close(dest_fd);

        // Señales
        sigset_t empty_set;
        sigemptyset(&empty_set);
        if(sigprocmask(SIG_SETMASK, &empty_set, nullptr) == -1) _exit(125);

        // Ejecucion
        std::vector<char*> argv_exec;
        argv_exec.reserve(filter_args.size() + 2);
        argv_exec.push_back(const_cast<char*>(filter_path.c_str()));
        for(const auto args : filter_args) {
            argv_exec.push_back(const_cast<char*>(args.c_str()));
        }
        argv_exec.push_back(nullptr);

        execv(filter_path.c_str(), argv_exec.data());

        // Errores por si falla la ejecucion
        if(errno == EACCES | errno == ENOEXEC) _exit(126);
        if(errno == ENOENT) _exit(127);
        _exit(125);
    }

    // BLOQUE 3: Codigo del proceso padre.
    close(pipe_fds[0]);
    constexpr std::size_t buffer_size = 256;
    std::vector<std::uint8_t> buffer(buffer_size);
    std::optional<std::unexpected<std::system_error>> io_error;

    while(true) {
        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            io_error = system_error_from_errno(std::format("error al leer el archivo {}", src_path));
            break;
        }
        if(bytes_to_read == 0) break; // EOF

        std::uint8_t sum = 0;
        for(std::size_t i = 0; i < static_cast<std::size_t>(bytes_to_read); ++i) {
            sum += buffer[i];
        }

        std::cout << std::format("copy_file_filtered: read {} sum={}", bytes_to_read, sum);

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);
        while(total_written < bytes_to_write) {
            ssize_t written = write(pipe_fds[1], buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                io_error = system_error_from_errno(std::format("error al escribir en la tuberia."));
                break;
            }
            total_written += static_cast<std::size_t>(written);
            std::cout << std::format("copy_file_filtered: write {}", written);
        }
        if(io_error.has_value()) break;
    }

    close(src_fd);
    close(pipe_fds[1]);

    // BLOQUE 4: Esperar al proceso hijo con waitpid() y traducir resultado

    int status = 0;
    while(waitpid(pid, &status, 0) != -1) {
        if(errno == EINTR) continue;
        if(io_error.has_value()) {
            return *io_error;
        }
        return system_error_from_errno("error al esperar al proceso hijo con waitpid().");
    }

    if(io_error.has_value()) return *io_error;

    if(WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if(exit_code == 0) return {};
        if(exit_code == 127) {
            return std::unexpected(std::system_error(ENOENT, std::system_category(), std::format("no se encontro el comando {}", filter_path)));
        }
        if(exit_code == 126) {
            return std::unexpected(std::system_error(EACCES, std::system_category(), std::format("no se pudo ejecutar el comando {}", filter_path)));
        }
        if(exit_code == 125) {
            return std::unexpected(std::system_error(EIO, std::system_category(), std::format("error al preparar la ejecucion de {}", filter_path)));
        }
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando {} termino con codigo {}", filter_path, exit_code)));
    }

    if(WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando {} termino por la señal {}", filter_path, sig)));
    }

    return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando {} termino de forma inesperada.", filter_path)));
}

// 10. Programa principal

int protected_main(int argc, char* argv[]) {

    // Bloquear señales.
    auto sig_result = block_sigpipe();
    if(!sig_result.has_value()) {
        std::cerr << std::format("copy_case: {}", sig_result.error().what());
        return EXIT_FAILURE;
    }

    // Parsear argumentos.
    auto argumentos = parse_arguments(argc, argv);
    if(!argumentos.has_value()) {
        switch(argumentos.error()) {
            case ParseArgsError::unknown_option:
                std::cerr << "copy_case: error: opcion desconocida.";
                break;
            case ParseArgsError::too_many_arguments:
                std::cerr << "copy_case: error: demasiados argumentos.";
                break;
            case ParseArgsError::missing_arguments:
                std::cerr << "copy_case: error: debes indicar ORIGEN y DESTINO.";
                break;
            case ParseArgsError::conflicting_options:
                std::cerr << "copy_case: error: las opciones -u y -l son incompatibles.";
                break;
        }
        format_usage(std::string(argv[0]));
        return EXIT_FAILURE;
    }

    Options options = argumentos.value()
    
    if(!is_reg_file(options.src_path)) {
        std::cerr << std::format("copy_case: error: el archivo origen {} no es un archivo regular.");
        return EXIT_FAILURE;
    }

    // Obtener el comando del filtro
    std::optional<std::string> filter_path;
    if(options.filtro != FilterType::NONE) {
        std::string command = get_filter_command(options.filtro);
        filter_path = find_command(command);
        if(!filter_path.has_value()) {
            std::cerr << std::format("copy_case: error: {} no esta instalado.", command);
            return EXIT_FAILURE;
        }
    }

    // Construimos ruta absoluta
    std::filesystem::path final_dest(options.dest_path);
    if(is_directory(final_dest)) {
        std::filesystem::path src_filename = std::filesystem::path(options.src_path).filename();
        final_dest /= src_filename;
    }

    std::string final_dest_str = final_dest.string() + get_filter_extension(options.filtro);

    if(are_same_file(options.src_path, final_dest_str)) {
        std::cerr << "copy_case: error: ORIGEN y DESTINO son el mismo archivo.";
        return EXIT_FAILURE;
    }

    // Ejecutar copy con o sin filtro
    std::expected<void, std::system_error> copy_result;
    if(options.filtro != FilterType::NONE) {
        auto filter_args = get_filter_arguments(options.filtro);
        copy_result = copy_file_filtered(options.src_path, final_dest_str, filter_path, filter_args);
    } else {
        copy_result = copy_file(options.src_path, final_dest_str);
    }

    if(!copy_result.has_value()) {
        std::cerr << std::format("copy_case: {}", copy_result.error().what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("copy_case: error inesperado ({}): {}", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("copy_case: error inesperado: {}", e.what());
    }
    return EXIT_FAILURE;
}
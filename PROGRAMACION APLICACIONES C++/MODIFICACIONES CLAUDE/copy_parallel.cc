// Crear un programa copy_parallel que copia varios archivos a la vez, un hilo por archivo, a un directorio de destino

// ./copy_parallel ORIGEN... DIRECTORIO_DESTINO

// SIGUSR1 : muestra una línea por archivo con su progreso, sin detener las copias.
// SIGINT o SIGTERM : cancelan todas las copias en curso y eliminan los archivos incompletos.
//  Los archivos que ya estaban copiados por completo se conservan. Si falla un archivo, no se detienen los demás, pero el programa termina con error.

#include <iostream>
#include <format>
#include <cerrno>
#include <string>
#include <vector>
#include <string_view>
#include <optional>
#include <expected>

#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>
#include <unistd.h>
#include <fcntl.h>
#include <system_error>
#include <exception>
#include <cstddef>
#include <cstdlib>
#include <cstdint>
#include <signal.h>
#include <stop_token>
#include <atomic>
#include <thread>
#include <set>

// 0. Estructuras

struct Options {
    std::vector<std::string> src_paths;
    std::string dest_dir;
};

enum class ParseArgsError {
    missing_arguments
};

struct CopyProgress {
    std::string src_path;
    std::string dest_path;
    std::size_t total_bytes=0;
    std::atomic<std::size_t> copied_bytes=0;
};

// 1. Manejo de errores.

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}

// 2. Sistema de archivos.

bool is_regular_file(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return false;
    return S_ISREG(st.st_mode);
}

std::string make_dest_path(const std::string& src_path, const std::string& base_dest) {
    if(is_directory(base_dest)) {
        std::filesystem::path src{src_path};
        std::filesystem::path dst{base_dest};
        dest /= src.filename();
        return dest.string();
    }
    return base_dest;
}

bool are_same_file(const std::string& src, const std::string& dest) {
    struct stat src_st{};
    struct stat dest_st{};
    if(stat(src.c_str(), &src_st) == -1 || stat(dest.c_str(), &dest_st) == -1) return false;
    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
}

std::expected<std::size_t, std::system_error> get_file_size(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return system_error_from_errno(std::format("error al consultar el tamaño del archivo {}", path));
    return static_cast<std::size_t>(st.st_size);
}

// 3. Funcion de copia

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

    constexpr std::size_t buffer_size = 8192;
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

// 4. Linea de comandos

void format_usage(const std::string& prog_name) {
    std::cerr << std::format("uso: {} ORIGEN ... DESTINO", prog_name);
}

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]) {
    if(argc < 3) {
        return std::unexpected(ParseArgsError::missing_arguments);
    }

    Options options;
    const int ultimo_src = argc - 1;
    options.src_paths.reserve(static_cast<std::size_t>(ultimo_src - 1));

    for(int i = 1; i < ultimo_src; ++i) {
        options.src_paths.emplace_back(argv[i]);
    }
    options.dest_dir = argv[argc - 1];
    return options;
}

// 5. Bloqueo de señales

std::expected<void, std::system_error> block_signals() {
    sigset_t signal_set{};
    sigemptyset(&signal_set);
    sigaddset(&signal_set, SIGINT);
    sigaddset(&signal_set, SIGTERM);
    sigaddset(&signal_set, SIGUSR1);

    int error = pthread_sigmask(SIG_BLOCK, &signal_set, nullptr);
    if(error != 0) {
        return std::unexpected(std::system_error(error, std::system_category(), "error al bloquear las señales."));
    }
    return {};

}

// 6. Funcion de copia para hilos

std::expected<void, std::system_error> copy_file_hilos(CopyProgress& progress, std::stop_token stop_token) {
    int src_fd = open(progress.src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno(std::format("error al abrir el archivo {}", src_path));
    }

    int dest_fd = open(progress.dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("error al abrir el archivo {}", dest_path));
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 256;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        if(stop_token.stop_requested()) {
            close(src_fd);
            close(dest_fd);
            unlink(progress.dest_path.c_str());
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

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);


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
            progress.copied_bytes.fetch_add(static_cast<std::size_t>(written));
        }
    }

    close(src_fd);
    close(dest_fd);
    return {};
}

// 7. Hilo de trabajo

void copy_worker(CopyProgress& progress, std::stop_token stop_token, std::expected<void, std::system_error>& result) {
    try {
        result = copy_file_hilos(progress, stop_token);
    } catch (const std::exception& e) {
        result = std::unexpected(std::system_error(EIO, std::system_category(), e.what()));
    } catch (...) {
        result = std::unexpected(std::system_error(EIO, std::system_category(), "excepcion desconocida en hilo."));
    }
}

// 8. Hilo de señales

void wait_for_signals(const std::vector<CopyProgress>& progress_vector, std::stop_source stop_source) {
    try {
        sigset_t signal_set{};
        sigemptyset(&signal_set);
        sigaddset(&signal,SIGUSR1);
        sigaddset(&signal,SIGTERM);
        sigaddset(&signal,SIGINT);
        
        constexpr timespec timeout{.tv_sec = 0, .tv_nsec = 100'000'000};
        while(!stop_source.stop_requested()) {
            int signum = sigtimedwait(&signal_set, nullptr, &timeout);
            if(signum == -1) {
                if(errno == EAGAIN || errno == EINTR) continue;
                break;
            }
            if(signum == SIGUSR1) {
                for(const auto& item : progress_vector) {
                    const std::size_t copied = item.copied_bytes.load();
                    const std::size_t total = item.total_bytes;
                    const double percent = (total > 0) ? (static_cast<double>(copied) * 100.0) / static_cast<double>(total); : 100.0;
                    std::cerr << std::format("copy_parallel: {}: {} de {} bytes ({}%)", item.src_path, copied, total, percent);
                }
            } else if (signum == SIGINT || signum == SIGTERM) {
                stop_source.request_stop();
            }
        }
    } catch (...) {
        stop_source.request_stop();
    }
}

// 9. Programa principal

int protected_main(int argc, char* argv[]) {

    auto block_result = block_signals();
    if(!block_result.has_value()) {
        std::cerr << std::format("copy_parallel: error: {}", block_result.error().what());
        return EXIT_FAILURE;
    }

    auto argumentos = parse_arguments(argc, argv);
    if(!argumentos.has_value()) {
        std::cerr << "copy_parallel: faltan argumentos.";
        format_usage(argv[0]);
        return EXIT_FAILURE;
    }

    Options& options = argumentos.value();

    if(!is_directory(options.dest_dir)) {
        std::cerr << std::format("copy_parallel: error: {} no es un directorio existente.", options.dest_dir);
        return EXIT_FAILURE;
    }

    std::vector<std::string> dest_paths;
    dest_paths.reserve(options.src_paths.size());
    std::set<std::string> unique_dests;

    for(const auto& src : options.src_paths) {
        if(!is_regular_file(src)) {
            std::cerr << std::format("copy_parallel: {} no es un archivo regular.", src);
            return EXIT_FAILURE;
        }
        std::string dest = make_dest_path(src, options.dest_dir);
        if(are_same_file(src, dest)) {
            std::cerr << std::format("copy_parallel: {} y {} son el mismo archivo.", src, dest);
            return EXIT_FAILURE;
        }
        if(!unique_dests(dest).second) {
            std::cerr << std::format("copy_parallel: destino duplicado {}", dest);
            return EXIT_FAILURE;
        }
        dest_paths.emplace_back(dest);
    }

    const std::size_t file_count = options.src_paths.size();
    std::vector<CopyProgress> progress_vector(file_count);
    std::vector<std::expected<void, std::system_error>> results(file_count);

    for(std::size_t i = 0; i < file_count; ++i) {
        auto size_res = get_file_size(options.src_paths[i]);
        if(!size_res.has_value()) {
            std::cerr << std::format("copy_parallel: error: {}", size_res.error().what());
            return EXIT_FAILURE;
        }
        progress_vector[i].src_path = options.src_paths[i];
        progress_vector[i].dest_path = dest_paths[i];
        progress_vector[i].total_bytes = *size_res;
    }

    std::stop_source stop_source;

    std::jthread signal_thread(wait_for_signals, std::cref(progress_vector), stop_source);
    {
        std::vector<std::jthread> copy_threads;
        copy_threads.reserve(file_count);

        for(std::size_t i = 0; i < file_count; i++) {
            copy_threads.emplace_back(copy_worker, std::ref(progress_vector[i]), stop_source.get_token(), std::ref(results[i]));
        }
    }

    stop_source.request_stop();

    int exit_code = EXIT_SUCCESS;
    for(std::size_t i = 0; i < file_count; ++i) {
        if(!results[i].has_value()) {
            exit_code = EXIT_FAILURE;

            const std::system_error& error = results[i].error();
            if(error.code().value() == ECANCELED) {
                std::cerr << std::format("copy_parallel: copia cancelada, se ha eliminado {}", progress_vector[i].dest_path);
            } else {
                std::cerr << std::format("copy_parallel: error en '{}' : {}", progress_vector[i].src_path, error.what());
            }
        }
    }
    return exit_code;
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
// compilation: g++ -std=c++23 -Wall -Wextra -pthread copy_cancel.cc -o copy_cancel
// exec: ./copy_cancel ORIGEN DESTINO &

// Crear un programa copy_cancel que copia un archivo mientras atiende
// señales, usando tres hilos (main, copia y señales):

// SIGUSR1 : muestra por la salida estándar los bytes copiados, el total y el porcentaje,sin detener la copia.
// SIGINT : cancela la copia y borra el archivo de destino parcial.
// SIGTERM : cancela la copia pero conserva el archivo parcial.

#include <iostream>
#include <format>
#include <expected>
#include <system_error>
#include <exception>
#include <utility>
#include <string>
#include <string_view>
#include <vector>
#include <optional>
#include <cstdlib>
#include <cstdint>
#include <cstddef>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <stop_token>
#include <thread>
#include <filesystem>
#include <atomic>

// 0. Estructura CopyProgress

struct CopyProgress {
    std::string src_path;
    std::string dest_path;
    std::size_t total_bytes = 0;
    std::atomic<std::size_t> contador_bytes_copiados{0};
    std::atomic<bool> keep_partial{false};
}

// 1. Comprobaciones de la linea de comandos

void format_usage() {
    std::cerr << "uso: ./copy_cancel ORIGEN DESTINO &";
}

bool check_args(int argc, char* argv[]) {
    if(argc != 3) {
        format_usage();
        return false;
    }
    return true;
}

// 2. Manejo de errores

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}

// 3. Consultas al sistema de archivos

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

bool are_same_file(const std::string& src, const std::string& dest) {
    struct stat src_st{};
    struct stat dest_st{};
    if(stat(src.c_str(), &src_st) == -1 || stat(dest.c_str(), &dest_st) == -1) return false;
    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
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

std::expected<std::size_t, std::system_error> get_file_size(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) return system_error_from_errno(std::format("error al consultar el tamaño del archivo {}", path));
    return static_cast<std::size_t>(st.st_size);
}

// 4. Funcion de copia en bloques de 4096 B

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms = 0644) {
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno(std::format("error al abrir {}", src_path));
    }

    int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("erorr al abrir {}", dest_path));
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 4 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer {}", src_path));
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
                auto error = system_error_from_errno(std::format("error al escribir {}", dest_path));
                close(src_fd);
                close(dest_fd);
                return error;
            }
            total_written += static_cast<std::size_t>(written);
        }
    }
    close(src_fd);
    close(dest_fd);
    return {}
}

// 5. Bloqueo de señales

std::expected<void, std::system_error> block_signals() {
    sigset_t signal_set;
    sigemptyset(&signal_set);
    sigaddset(&signal_set, SIGINT);
    sigaddset(&signal_set, SIGTERM);
    sigaddset(&signal_set, SIGUSR1);

    int error = pthread_sigmask(SIG_BLOCK, &signal_set, nullptr);
    if(error != 0) {
        return std::unexpected(std::system_error(error, std::system_category(), "error al bloquear las señales en main."));
    }
    return {};
}


// 6. Funcion de copia modificada con CopyProgress y std::stop_token()

std::expected<void, std::system_error> copy_file_2(CopyProgress& progress, 
std::stop_token stop_token, mode_t dest_perms = 0644) {

    int src_fd = open(progress.src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno(std::format("error al abrir {}", src_path));
    }

    int dest_fd = open(progress.dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("erorr al abrir {}", dest_path));
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 4 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        // Comprobacion stop_token en lectura
        if(stop_token.stop_requested()) {
            close(src_fd);
            close(dest_fd);
            if(!progress.keep_partial.load()) {
                unlink(progress.dest_path.c_str());
            }
            return std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia cancelada."));
        }

        ssize_t bytes_to_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_to_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer {}", src_path));
            close(src_fd);
            close(dest_fd);
            return error;
        }
        if(bytes_to_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_to_read);

        while(total_written < bytes_to_write) {
            // Comprobacion stop_token en escritura
            if(stop_token.stop_requested()) {
                close(src_fd);
                close(dest_fd);
                if(!progress.keep_partial.load()) {
                    unlink(progress.dest_path.c_str());
                }
                return std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia cancelada."));
            }

            ssize_t written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno(std::format("error al escribir {}", dest_path));
                close(src_fd);
                close(dest_fd);
                return error;
            }
            total_written += static_cast<std::size_t>(written);
            progress.total_bytes.fetch_add(static_cast<std::size_t>(written));
        }
    }
    close(src_fd);
    close(dest_fd);
    return {}
}

// 7. Hilo de señales.

void wait_for_signals(CopyProgress& progress, std::stop_source stop_source) {
    sigset_t signal_set{};
    sigemptyset(&signal_set);
    sigaddset(&signal, SIGINT);
    sigaddset(&signal, SIGTERM);
    sigaddset(&signal, SIGUSR1);

    constexpr timespec timeout{.tv_sec = 0, .tv_nsec = 100'000'000}; // 100ms de tiempo maximo de espera por iteracion.
    while(!stop_source.stop_requested()) {
        int signum = sigtimedwait(&signal_set, nullptr, &timeout);
        if(signum == -1) {
            if(errno == AGAIN || errno == EINTR) continue;
            break;
        }

        if(signum == SIGINT) {
            std::cerr << "Señal SIGINT recibida. Cancelando copia y eliminando archivo parcial.";
            stop_source.request_stop();
        } else if (signum == SIGTERM) {
            std::cerr << "Señal SIGTERM recibida. Cancelando copia y conservando archivo parcial.";
            progress.keep_partial.store(true);
            stop_source.request_stop();
        } else if (signum == SIGUSR1) {
            std::size_t porcentaje = (total_bytes == 0) ? 100 : ((progress.contador_bytes_copiados.load() * 100) / progress.total_bytes);
            std::cerr << std::format("Señal SIGUSR1 recibida. Bytes copiados = {}, Total de bytes = {}, Porcentaje = {}%", progress.contador_bytes_copiados.load(),
        progress.total_bytes, porcentaje);
        }
    }
}

// 8. Hilo de trabajo

void copy_worker(CopyProgress& progress, std::stop_source stop_source, std::expected<void, std::system_error>& result) {
    result = copy_file_2(progress, stop_source.get_token());
    stop_source.request_stop();
}

// 9. Programa principal

int protected_main(int argc, char* argv[]) {
    // Bloquear señales
    auto block_result = block_signals();
    if(!block_result.has_value()) {
        std::cerr << std::format("copy_cancel: {}", block_result.error().what());
        return EXIT_FAILURE;
    } 

    if(!check_args(argc, argv)) {
        return EXIT_FAILURE;
    }

    std::string src_path = argv[1];
    std::string dest_arg= argv[2];

    if(!is_regular_file(src_path)) {
        std::cerr << std::format("copy_cancel: error: el archivo origen {} no es un archivo regular.", src_path);
        return EXIT_FAILURE;
    }

    std::string dest_path = make_dest_path(src_path, dest_arg);

    if(are_same_file(src_path, dest_path)) {
        std::cerr << std::format("copy_cancel: error: ORIGEN ({}) y DESTINO ({}) son el mismo archivo.", src_path, dest_path);
        return EXIT_FAILURE;
    }

    // Tamaño del archivo origen
    auto size_result = get_file_size(src_path);
    if(!size_result.has_value()) {
        std::cerr << std::format("copy_cancel: error: {}", size_result.error().what());
        return EXIT_FAILURE;
    }

    // Estructura CopyProgress
    CopyProgress progress;
    progress.src_path = src_path;
    progress.dest_path = dest_path;
    progress.total_bytes = size_result.value();

    // Hilos
    std::stop_source stop_source;
    std::expected<void, std::system_error> copy_result;

    std::jthread signal_thread(wait_for_signals, std::ref(progress), stop_source); 
    {
        std::jthread worker_thread(copy_worker, std::ref(progress), stop_source.get_token(), std::ref(copy_result));
    }

    // Interpretar el resultado de copy_result
    if(!copy_result.has_value()) {
        if(copy_result.error().code().value() == ECANCELED) {
            if(progress.keep_partial.load()) {
                std::cerr << std::format("copy_cancel: copia cancelada y se conserva el archivo parcial {}", progress.dest_path);
            } else {
                std::cerr << std::format("copy_cancel: copia cancelada y no se conserva el archivo parcial {}", progress.dest_path);
            }
        } else {
            std::cer << std::format("copy_cancel: {}", copy_result.error().what());
        }
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("copy_cancel: error inesperado ({}): {}", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("copy_cancel: error inesperado: {}", e.what());
    }
    return EXIT_FAILURE;
}



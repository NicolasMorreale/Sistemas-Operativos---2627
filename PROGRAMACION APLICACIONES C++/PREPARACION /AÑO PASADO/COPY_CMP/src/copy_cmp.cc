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

#include "copy_cmp.h"
#include <cerrno>
#include <iostream>
#include <vector>
#include <sys/stat.h> // stat()
#include <csignal> // sigset_t
#include <utility> // std::move()
#include <cstdlib> // std::getenv()
#include <cstdint> // std::uint8_t
#include <fcntl.h> // open()
#include <unistd.h> // read(), write(), close(), pipe(), fork()
#include <format> // std::format()
#include <sys/wait.h> // waitpid()

// 1. Argumentos de la linea de comandos.

bool check_args(int argc, char* argv[]) {
    if(argc != 2) {
        std::cerr << std::format("copy_cmp: uso: {} ruta_archivo_origen", argv[0]);
        return false;
    }
    return true;
}

// 2. Consultas al sistema de archivos.

bool is_reg_file(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) != 0) {
        return false;
    }
    return S_ISREG(st.st_mode);
}

bool is_directory(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) != 0) {
        return false;
    }
    return S_ISDIR(st.st_mode);
}

bool file_exists(const std::string& path) {
    struct stat st{};
    return stat(path.c_str(), &st) == 0º;
}

// 3. Manejo de errores.

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}

// 4. Bloqueo de señales.

std::expected<void, std::system_error> block_sigusr1() {
    sigset_t usr1_set{};
    sigemptyset(&usr1_set);
    sigaddset(&usr1_set, SIGUSR1);

    if(sigprocmask(SIG_BLOCK, &usr1_set, nullptr) == -1) {
        return system_error_from_errno("error al bloquear la señal SIGUSR1.");
    }
    return {};
}

std::expected<void, std::system_error> wait_for_sigusr1() {
    sigset_t wait_set{};
    sigemptyset(&wait_set);
    sigaddset(&wait_set, SIGUSR1);

    siginfo_t info{};
    while(true) {
        int sig = sigwaitinfo(&wait_set, &info);
        if(sig == -1) {
            if(errno == EINTR) continue;
            return system_error_from_errno("error al esperar la señal SIGUSR1.");
        }
        if(sig == SIGUSR1) return info.si_pid;
    }
}

// 5. Variable de entorno HOME

std::optional<std::string> get_environment_variable(const std::string& name) {
    const char* value = std::getenv(name.c_str());
    if(!value) {
        return std::nullopt;
    }
    return std::string{value};
}

// 6. Funcion de copia XOR 

std::expected<void, std::system_error> copy(const std::string& src_path, const std::string& dest_path, bool to_stdout, mode_t dest_perms) {
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir el archivo origen '{}'", src_path));

    int dest_fd = STDOUT_FILENO;
    if(!to_stdout) {
        mode_t old_mask = umask(0002);
        dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
        umask(old_mask);

        if(dest_fd == -1) {
            auto error = system_error_from_errno(std::format("error al abrir el archivo destino '{}'", dest_path));
            close(src_fd);
            return error;
        }
    }

    constexpr std::size_t buffer_size = 256;
    constexpr std::uint8_t xor_mask = 42;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        ssize_t bytes_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer el archivo origen '{}'", src_path));
            close(src_fd);
            if(!to_stdout) close(dest_fd);
            return error;
        }

        if(bytes_read == 0) break; // EOF

        // Aplicar mascara de XOR con 42 a cada byte leido
        for(int i = 0; i < bytes_read; i++) {
            buffer[i] ^= xor_mask;
        }

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_read);

        while(total_written < bytes_to_write) {
            ssize_t written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno("error al escribir los datos transformados.");
                close(src_fd);
                if(!to_stdout) close(dest_fd);
                return error;
            }
        }
        total_written += static_cast<std::size_t>(written);
    }

    close(src_fd);
    if(!to_stdout) close(dest_fd);
    return {};
}

// 7. Funcion de comparacion que usa la funcion de copia. (Parte 2)

std::expected<void, std::system_error> compare_with_ref(const std::string& src_path, const std::string& ref_path) {

    // BLOQUE 1: Crear tuberia y proceso hijo
    int pipe_fds[2];
    if(pipe(pipe_fds) == -1) return system_error_from_errno("error al crear la tuberia");

    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear el proceso hijo.");
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        return error;
    }

    // BLOQUE 2: Codigo del proceso hijo (cmp - ~/copy_cmp/cmp.ref)
    if(pid == 0) {
        close(pipe_fds[1]);

        if(dup2(pipe_fds[0], STDIN_FILENO) == -1) std::exit(errno);
        close(pipe_fds[0]);

        execlp("cmp", "cmp", "-", ref_path.c_str(), static_cast<char*>(nullptr));

        std::exit(errno);
    }

    // BLOQUE 3: Codigo del proceso padre
    close(pipe_fds[0]);

    int saved_stdout = dup(STDOUT_FILENO);
    if(saved_stdout == -1) {
        auto error = system_error_from_errno("error al duplicar stdout.");
        close(pipe_fds[1]);
        waitpid(pid, nullptr, 0);
        return error;
    }

    if(dup2(pipe_fds[1], STDOUT_FILENO) == -1) {
        auto error = system_error_from_errno("error al redirigir stdout a la tuberia.");
        close(pipe_fds[1]);
        waitpid(pid, nullptr, 0);
        return error;
    }
    close(pipe_fds[1]);

    auto copy_result = copy(src_path, "", true);

    if(dup2(saved_stdout, STDOUT_FILENO) == -1) {
        auto error = system_error_from_errno("error al restaurar stdout.");
        close(saved_stdout);
        waitpid(pid, nullptr, 0);
        return error;
    }
    close(saved_stdout);

    // BLOQUE 4: Esperar al proceso hijo cmp e interpretar su codigo de salida.
    int status = 0;
    while (waitpid(pid, &status, 0) == -1) {
        if(errno != EINTR) {
            if(!copy_result.has_value()) return std::unexpected(copy_result.error());
            return system_error_from_errno("error al esperar al proceso hijo cmp.");
        }
    }
    
    if(!copy_result.has_value()) return std::unexpected(copy_result.error());

    // Si tuvo exito o cerro por codigo de error.
    if(WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if(exit_code == 0) {
            std::cout << "Comparacion correcta.\n";
        } else if (exit_code == 1) {
            std::cerr << "copy_cmp: El programa ha detectado diferencias en los archivos.\n";
        } else {
            std::cerr << std::format("copy_cmp: error en el proceso hijo (codigo {}).\n", exit_code);
        }
    }

    // Si termino por una señal.
    if(WIFSGINALED(status)) {
        std::cerr << std::format("copy_cmd: el proceso hijo cmp termino por la señal {}.\n", WTERMSIG(status));
    }

    return {};
}

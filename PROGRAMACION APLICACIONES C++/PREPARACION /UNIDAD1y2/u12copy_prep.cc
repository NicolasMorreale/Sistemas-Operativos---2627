/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 04/12/2026
**/

#include "u12copy_prep.h"

// Gestion de errores y señales.

#include <cerrno> // errno
#include <utility> // std::move(), std::unreachable()

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}


std::expected<void, std::system_error> block_sigpipe() {
    sigset_t sigpipe_set;
    sigemptyset(sigpipe_set);
    sigaddset(&sigpipe_set, SIGPIPE);

    if(sigprocmask(SIG_BLOCK, &sigpipe_set, nullptr) == -1) return system_error_from_errno("error al bloquear la señal SIGPIPE.");
    return {};
}



// Procesamiento de la linea de comandos.

#include <iostream> // std::cerr
#include <format> // std::format()

void format_usage() {
    std::cerr << std::format("uso: copy [-z | -j | -x] ORIGEN DESTINO\n");
}


#include <unistd.h> // getopt(), optind

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]) {
    Options options;

    // El ':' silencia los mensajes de error automaticos de getopt() y hace que devuelva '?' si hay opcion desconocida.
    for(int opt; (opt = getopt(argc, argv, ":zjx")) != -1) {
        switch(opt) {
            case 'z':
                if(options.compression != Options::CompressionType::NONE) return std::unexpected(ParseArgsError::multiple_compression_options); 
                options.compression = Options::CompressionType::GZIP;
                break;
            case 'j':
                if(options.compression != Options::CompressionType::NONE) return std::unexpected(ParseArgsError::multiple_compression_options);
                options.compression = Options::CompressionType::BZIP2;
                break;  
            case 'x':
                if(options.compression != Options::CompressionType::NONE) return std::unexpected(ParseArgsError::multiple_compression_options);
                options.compression = Options::CompressionType::XZ;
                break;
            case '?':
            default:
                return std::unexpected(ParseArgsError::unknown_option);
        }   
    }

    int positional_arg = argc - optind;
    if (positional_arg < 2) {
        return std::unexpected(ParseArgsError::missing_arguments);
    }
    if(positional_arg > 2) {
        return std::unexpected(ParseArgsError::too_many_arguments);
    }

    options.src_path = argv[optind];
    options.dest_path = argv[optind + 1];
    return options;
}



// Compresion de archivos.

std::string get_compression_command(Options::CompressionType compression) {
    switch(compression) {
        case Options::CompressionType::GZIP:
            return "gzip";
        case Options::CompressionType::BZIP2:
            return "bzip2";
        case Options::CompressionType::XZ:
            return "xz";
        case Options::CompressionType::NONE:
            return "";
    }
    std::unreachable(); // Para evitar que el compilador lance advertencias.
}


std::string get_compression_extension(Options::CompressionType compression) {
    switch(compression) {
        case Options::CompressionType::GZIP:
            return ".gz";
        case Options::CompressionType::BZIP2:
            return ".bz2";
        case Options::CompressionType::XZ:
            return ".xz";
        case Options::CompressionType::NONE:
            return "";
    }
    std::unreachable(); // Para evitar que el compilador lance advertencias.
}



// Manipulacion de la variable de entorno PATH.

#include <cstdlib> // std::getenv()

std::optional<std::string> get_environment_variable(const std::string& name) {
    const char* value = std::getenv(name.c_str());
    if(!value) {
        return std::nullopt;
    }
    return std::string{value};
}

#include <cstddef> // std::size_t
#include <filesystem> // std::filesystem::path

std::optional<std::string> find_command(const std::string_view command) {
    if(command.empty) {
        return std::nullopt;
    }

    auto path_env = get_environment_variable("PATH");
    if(!path_env.has_value()) {
        return std::nullopt;
    }

    // En este string_view tenemos algo asi como /usr/bin/sbin:/usr/bin/local, separaremos usando el ':'
    std::string_view path_view{path_env.value()};
    std::size_t start{0};

    while(true) {
        std::size_t end = path_view.find(':', start);
        std::string_view dir = (end == std::string_view::npos) ? path_view.substr(start) : path_view.substr(start, end - start);

        // En POSIX, una entrada vacía en PATH equivale al directorio actual "."
        std::filesystem::path candidate{dir.empty() ? '.' : dir};
        candidate /= command;
        std::string candidate_str = candidate.string();

        // Comprobamos que archivo existe y tiene permisos de ejecucion para el proceso actual.
        if(access(candidate_str.c_str(), X_OK) == 0) return candidate_str;
        if(end == std::string_view::npos) break;

        start = end + 1;
    }

    return std::nullopt;
}



// Consultas al sistema de archivos.

#include <sys/stat.h> // struct stat, stat(), S_ISDIR()

bool is_directory(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) != 0) return false;

    return S_ISDIR(st.st_mode);
}

bool is_same_file(const std::string& src_path, const std::string& dest_path) {
    struct stat src_st{};
    struct stat dest_st{};

    if(stat(src_path.c_str(), &src_st) != 0 || stat(dest_path.c_str(), &dest_st) != 0) return false;

    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
}



// Funcion para copiar archivos.

#include <vector> // std::vector
#include <cstdint> // std::uint8_t
#include <fcntl.h> // open(), O_RDONLY, O_WRONLY, O_CREAT, O_TRUNC

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, mode_t dest_perms) {
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir el archivo de origen '{}'", src_path));

    int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if(dest_fd == -1) {
        auto error = system_error_from_errno(std::format("error al abrir el fichero de destino '{}'", dest_path));
        close(src_fd);
        return error;
    }

    // Buffer dinamico de 128kiB
    constexpr std::size_t buffer_size = 128 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    // Bucle principal de lectura/escritura.
    while(true) {
        // Almacena cuantos bytes pudo leer read() en esta iteracion.
        ssize_t bytes_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno(std::format("error al leer el archivo origen '{}'", src_path));
            close(src_fd);
            close(dest_fd);
            return error;
        }

        if(bytes_read == 0) break; // EOF

        
        // Total de bytes volcados con exito en el archivo DESTINO.
        std::size_t total_written = 0;
        // Total de bytes que hay que escribir en esta iteracion. (misma cantidad que se leyeron en esta iteracion)
        const auto bytes_to_write = static_cast<std::size_t>(bytes_read);

        while(total_written < bytes_to_write) {
            ssize_t bytes_written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);
            if(bytes_written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno(std::format("error al escribir en el archivo destino '{}'", dest_path));
                close(src_fd);
                close(dest_fd);
                return error;
            }
            total_written += static_cast<std::size_t>(bytes_written);
        }
    }

    // Cerramos descriptores y retornamos.
    close(src_fd);
    close(dest_fd);
    return {};
}



#include <sys/wait.h> // waitpid()

std::expected<void, std::system_error> copy_file_compressed(const std::string& src_path, const std::string& dest_path, 
const std::string& compression_path, mode_t dest_perms) {

    // --- BLOQUE 1 : Preparacion (abrir ORIGEN, crear tuberia y clonar proceso) ---
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) return system_error_from_errno(std::format("error al abrir el archivo origen '{}'", src_path));
    
    int pipe_fds[2];
    if(pipe(pipe_fds) == -1) {
        auto error = system_error_from_errno("error al crear la tuberia.");
        close(src_fd);
        return error;
    }

    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear al proceso hijo.");
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        close(src_fd);
        return error;
    }

    // --- BLOQUE 2 : Codigo del proceso hijo (pid == 0) ---
    if(pid == 0) {
        // Cerramos descriptor y extremo de escritura que el hijo no usa.
        close(src_fd);
        close(pipe_fds[1]); 

        // Redirigimos entrada estandar (tuberia) y salida estandar (archivo destino)
        if(dup2(pipe_fds[0], STDIN_FILENO) == -1) _exit(125);
        close(pipe_fds[0]);

        int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
        if(dest_fd == -1) _exit(125);
        if(dup2(dest_fd, STDOUT_FILENO) == -1) _exit(125);
        close(dest_fd);

        // Reestauramos la mascara de señales que estaba bloqueada (block_sigpipe()) antes de ejecutar el compresor
        sigset_t empty_set;
        sigemptyset(&empty_set);
        if(sigprocmask(SIG_SETMASK, &empty_set, nullptr) == -1) _exit(125);

        // Array de argumentos terminado en nullptr
        char* args[] = {const_cast<char*>(compression_path.c_str()), nullptr};
        // Ejecutamos el compresor
        execv(compression_path.c_str(), args);

        if(errno == EACCES || errno == ENOEXEC) _exit(126); // El archivo existe pero no tiene permisos de ejecución o no es un ejecutable válido.
        if(erno == ENOENT) _exit(127); // El ejecutable no existe
        _exit(125); // Cualquier otro error
    }

    // --- BLOQUE 3 : Codigo del proceso padre (lectura y envio por tuberia) ---
    close(pipe_fds[0]);
    constexpr std::size_t buffer_size = 128 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);
    std::optional<std::unexpected<std::system_error>> io_error;

    while(true) {
        ssize_t bytes_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_read == -1) {
            if(errno == EINTR) continue;
            io_error = system_error_from_errno(std::format("error al intentar leer el archivo origen '{}'", src_path));
            break;
        }

        if(bytes_read == 0) break; // EOF

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_read);

        while(total_written < bytes_to_write) {
            ssize_t written = write(pipe_fds[1], buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                io_error = system_error_from_errno("error al intentar escribir en la tuberia de compresion.");
                break;
            }
            total_written += static_cast<std::size_t>(written);
        }

        if(io_error.has_value()) break;
    }

    close(src_fd);
    close(pipe_fds[1]);

    // --- BLOQUE 4 : Recoger al proceso hijo (waitpid()) y traducir su resultado. ---
    int status = 0;
    // Detenemos al proceso padre para que espere al hijo
    while(waitpid(pid, &status, 0) == -1) {
        if(errno != EINTR) {
            if(io_error.has_value()) {
                return *io_error;
            }
            return system_error_from_errno("error al esperar al proceso de compresion.");
        }
    }

    if(io_error.has_value()) return *io_error;

    // Es true si el hijo termino normal, llamando a -exit()
    if(WIFEXITED(status)) {
        
        int exit_code = WEXITSTATUS(status); // Extraemos codigo de numerico de salida (0-255)
        // Exito en la compresion;
        if(exit_code == 0) return {}; 
        // No se encuentra el comando.
        if(exit_code == 127) {
            return std::unexpected(std::system_error(ENOENT, std::system_category(), std::format("no se encontro el comando '{}'", compression_path)));
        }
        // No hay permisos.
        if(exit_code == 126) {
            return std::unexpected(std::system_error(EACCES, std::system_category(), std::format("no se puede ejecutar el comando '{}'", compression_path)));
        }
        // Error de preparacion.
        if(exit_code == 125) {
            return std::unexpected(std::system_error(EIO, std::system_category(), std::format("error al preparar la ejecucion de '{}'", compression_path)));
        }
        // Cualquier otro
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' acabo con el codigo {}",
        compression_path, exit_code)));
    }

    // Es true si el hijo fue acabado por una señal (SIGKILL, SIGSEV)
    if(WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino por la señal '{}'", compression_path, sig)));
    }

    // Si no termino de las formas anteriores, es inesperado.
    return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino de forma inesperada.", compression_path)));
}
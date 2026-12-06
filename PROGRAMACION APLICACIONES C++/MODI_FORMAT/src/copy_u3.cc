/**
 * Universidad de La Laguna
 * Escuela Superior de Ingeniería y Tecnología
 * Grado en Ingeniería Informática
 * Asignatura: Sistemas Operativos
 * Curso: 2º
 * Autor: Nicolas Morreale Toledo
 * Correo: alu010829173@ull.edu.es
 * Fecha: 29/11/2026
**/

#include "copy_u3.h"
#include <cerrno>       // errno, EINTR
#include <utility>      // std::move()
#include <cstdlib>      // std::getenv()
#include <signal.h>     // sigset_t, sigemptyset(), sigaddset(), sigprocmask(), SIGPIPE, SIG_BLOCK
#include <pthread.h>    // pthread_sigmask()
#include <format>       // std::format()
#include <iostream>     // std::cerr
#include <unistd.h>     // getopt() [usa optind como indice], access(), X_OK, read(), write(), close(), ssize_t
#include <sys/stat.h>   // stat(), struct stat, S_ISDIR()
#include <filesystem>   // std::filesystem::path
#include <cstddef>      // std::size_t
#include <fcntl.h>      // open(), O_RDONLY, O_WRONLY, O_CREAT, O_TRUNC
#include <vector>       // std::vector
#include <cstdint>      // std::uint8_t

/**
 * @brief Captura el codigo de error actual del sistema operativo (errno), lo combina con el mensaje explicativo
 que le pases (context) y fabrica el objeto de error listo para devolverlo.
 * 
 * @param context Mensaje de error
 * @return std::unexpected<std::system_error> 
 */

std::unexpected<std::system_error> system_error_from_errno(std::string context) {
    return std::unexpected(std::system_error(errno, std::system_category(), std::move(context)));
}



/**
 * @brief Consulta el entorno del proceso (usando std::getenv) para obtener el valor de una variable como "PATH".
 * 
 * @param name 
 * @return std::optional<std::string> : Devuelve std::optional<std::string> porque una var. de entorno
  puede no existir, si solo devolviesemos un std::string, no se distingue entre una variable que existe pero esta vacia
  (VAR="") y una variable que no existe. Con std::optional, si existe devuelve el texto y sino std::nullopt
 */

std::optional<std::string> get_environment_variable(const std::string& name) {
    char* value = std::getenv(name.c_str());
    if(value != nullptr) {
        return std::string(value);
    }
    return std::nullopt;
}


/**
 * @brief En un programa con varios hilos no se debe usar sigprocmask() (cuyo comportamiento multihilo es indefinido en POSIX),
  sino pthread_sigmask(). Bloqueamos todas las señales del guion en el hilo principal antes de lanzar los hilos secundarios:
 * 
 * @return std::expected<void, std::system_error> 
 */

std::expected<void, std::system_error> block_signals() {

    // Declaramos sin inicializar (con basura) un sigset_t, que funciona como un
    //  mapa de bits, donde cada bit representa una señal del sistema POSIX.
    sigset_t signal_set;
    sigemptyset(&signal_set);
    sigaddset(&signal_set, SIGINT);
    sigaddset(&signal_set, SIGPIPE);
    sigaddset(&signal_set, SIGTERM);
    sigaddset(&signal_set, SIGHUP);
    sigaddset(&signal_set, SIGQUIT);
    sigaddset(&signal_set, SIGUSR1);
    sigaddset(&signal_set, SIGALRM);

    // pthread_sigmask retorna 0 si tiene exito, o sino el codigo de error positivo directamente (sin usar errno).
    int err = pthread_sigmask(SIG_BLOCK, &signal_set, nullptr);
    if (err != 0) {
        return std::unexpected(std::system_error(err, std::system_category(), "error al bloquear las señales en main."));
    }
    return {};

}



/**
 * @brief Imprime en stderr la linea de ayuda del programa.
 * 
 */

void format_usage() {
    std::cerr << std::format("uso: copy [-z | -j | -x]  [-v] ORIGEN DESTINO\n"); // --- MODIFICACION 30/11/2026 --- Añadimos -v
}



/**
 * @brief Recorre los argumentos que el usuario escribio en la terminal (usando getopt()), detecta si pidio -z,-j.-x y extrae las rutas ORIGEN DESTINO.
 * 
 * @param argc 
 * @param argv 
 * @return std::expected<Options, ParseArgsError> : Si todo es valido -> Retorna Options rellena con el tipo de compresion elegido, src_path y dest_path
    Si hubo un error -> Devuelve un valor de ParseArgsError (unknown_option, missing_arguments), no se usa system_error porque no es un fallo del SO.
 */ 

std::expected<Options, ParseArgsError> parse_arguments(int argc, char* argv[]) {
    // Crea la estructura con el valor por defecto (compression = CompressionType::NONE)
    Options options;
    bool compression_selected = false;
    // getopt() lee los argumentos de argv buscando opciones que empiecen por -
    // No hay opt++ ya que  el propio indice interno optind avanza automaticamente en cada llamada
    for(int opt; (opt = getopt(argc, argv, ":zjxv")) != -1;) {
        switch(opt) {
            case 'z':
                if(compression_selected) {
                    return std::unexpected(ParseArgsError::multiple_compression_options);
                }
                options.compression = CompressionType::GZIP;
                compression_selected = true;
                break;
            case 'j':
                if(compression_selected) {
                    return std::unexpected(ParseArgsError::multiple_compression_options);
                }
                options.compression = CompressionType::BZIP2;
                compression_selected = true;
                break;
            case 'x':
                if(compression_selected) {
                    return std::unexpected(ParseArgsError::multiple_compression_options);
                }
                options.compression = CompressionType::XZ;
                compression_selected = true;
                break;
            // --- MODIFICACION 30/11/2026 --- Añadimos el -v.
            case 'v':
                options.verbose = true;
                break;
            // Cuando getopt() recibe una opcion que no sea z,j,x , pone ?, lo usamos para devolver el default
            case '?':
            default:
                return std::unexpected(ParseArgsError::unknown_option);
        }
    }

    // Debe ser exactamente 2 los argumentos restantes: ORIGEN DESTINO
    int remaining_args = argc - optind;
    // Si hay menos, falta ORIGEN o DESTINO o ambos.
    if(remaining_args < 2) {
        return std::unexpected(ParseArgsError::missing_arguments);
    }
    // Si hay mas de dos, sobra almenos 1, no nos sirve.
    if(remaining_args > 2) {
        return std::unexpected(ParseArgsError::too_many_arguments);
    }

    // En caso de que remaining_args == 2, asignamos las rutas ORIGEN y DESTINO
    options.src_path = argv[optind];
    options.dest_path = argv[optind + 1];
    return options;
}



/**
 * @brief Determina si una ruta es un directorio valido.
 * 
 * @param path 
 * @return true 
 * @return false 
 */

bool is_directory(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) {
        return false;
    }
    return S_ISDIR(st.st_mode);
}



/**
 * @brief Determina si los directorios ORIGEN y DESTINO son el mismo.
 * 
 * @param src_path 
 * @param dest_path 
 * @return true 
 * @return false 
 */

bool is_same_file(const std::string& src_path, const std::string& dest_path) {
    struct stat src_st{};
    struct stat dest_st{};
    if(stat(src_path.c_str(), &src_st) == -1 || stat(dest_path.c_str(), &dest_st) == -1) {
        return false;
    }
    // Primero confirmamos que el id dispositivo (disco o sistema de archivos donde esta) sea el mismo, y luego
    // que el numero de inodo coincida (para identificar cualquier archivo se usa su st_dev y su st_ino)
    return (src_st.st_dev == dest_st.st_dev) && (src_st.st_ino == dest_st.st_ino);
}



/**
 * @brief Traduce / mapea el valor interno y devuelve el nombre exacto del programa ejecutable del sistema operativo que tendremos que buscar
 en el PATH y ejecutar despues ("gzip", "bzip2" o "xz").
 * 
 * @param compression 
 * @return std::string 
 */

std::string get_compression_command(CompressionType compression) {
    switch(compression) {
        case CompressionType::GZIP: return "gzip";
        case CompressionType::BZIP2: return "bzip2";
        case CompressionType::XZ: return "xz";
        case CompressionType::NONE: 
        default: return "";
    }
}



/**
 * @brief Funciona igual que get_compression_comand, pero ahora para la extension del archivo.
 * 
 * @param compression 
 * @return std::string 
 */

std::string get_compression_extension(CompressionType compression) {
    switch(compression) {
        case CompressionType::GZIP: return ".gz";
        case CompressionType::BZIP2: return ".bz2";
        case CompressionType::XZ: return ".xz";
        case CompressionType::NONE: 
        default: return "";
    }
}



/**
 * @brief Lee la variable de entorno PATH, la parte por los dos puntos (:) y busca en cada directorio si existe el programa "command" con permisos de ejecucion
 * 
 * @param command 
 * @return std::optional<std::string> : Si esta instalado -> retorna la ruta , en otro caso -> retorna std::nullopt
 */

std::optional<std::string> find_command(std::string_view command) {
    auto path_env = get_environment_variable("PATH");
    // Si la variable de entorno no existe o esta vacia -> return std::nullopt
    if(!path_env.has_value() || path_env->empty()) {
        return std::nullopt;
    }

    // Usamos std::string_view, porque solo crea un puntero con una longitud, sin reservar memoria dinamica.
    std::string_view path_view = *path_env;
    std::size_t start = 0;

    while(start <= path_view.size()) {
        std::size_t end = path_view.find(':', start);
        // Si end == std::string_view::npos, es el ultimo, que significa no encontrado
        // end == npos -> Extraemos desde start hasta el final
        // end != npos -> Encontro el ':', por tanto extraemos los caracteres que hayan entre start y ':'
        std::string_view dir = (end == std::string_view::npos) ? path_view.substr(start) : path_view.substr(start, end - start);

        if(!dir.empty()) {
            // Añade /command (/gzip, /bzip2, etc...)
            std::filesystem::path candidate = std::filesystem::path(dir) / command;
            // Convierte la ruta a cadena std::string para extraer su puntero de C con .c_str()
            std::string candidate_str = candidate.string();
            // Llamada al kernel para verificar dos cosas de la ruta:
            // 1. Que el archivo existe
            // 2. Que nuestro usuario tenga permisos de ejecucion (X_OK)
            if(access(candidate_str.c_str(), X_OK) == 0) {
                return candidate_str;
            }
        }

        // Si era el ultimo salimos del bucle.
        if(end == std::string_view::npos) {
            break;
        }
        // Si no era el ultimo, seguimos;
        start = end + 1;
    }
    return std::nullopt;
}



/**
 * @brief Unidad 1: Copia el contenido de ORIGEN (src_path) en DESTINO (dest_path)
 * 
 * @param src_path 
 * @param dest_path 
 * @param dest_perms 
 * @return std::expected<void, system_error> 
 */

std::expected<void, std::system_error> copy_file(const std::string& src_path, const std::string& dest_path, std::stop_token stop_token, mode_t dest_perms) {
    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno("error al abrir el archivo ORIGEN.");
    }

    int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
    if (dest_fd == -1) {
        auto error = system_error_from_errno("error al abrir el archivo DESTINO.");
        close(src_fd);
        return error;
    }

    constexpr std::size_t buffer_size = 128 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);

    while(true) {
        // Comprobamos stop_token.stop_requested() antes de cada lectura y escritura.
        //  Si el hilo de señales pidió detener la copia, cerramos los descriptores y devolvemos el código estándar ECANCELED.
        if(stop_token.stop_requested()) {
            close(src_fd);
            close(dest_fd);
            return std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia cancelada por el usuario."));
        }

        ssize_t bytes_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_read == -1) {
            if(errno == EINTR) continue;
            auto error = system_error_from_errno("error al leer el archivo ORIGEN.");
            close(src_fd);
            close(dest_fd);
            return error;
        }
        if(bytes_read == 0) break;

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_read);
        while(total_written < bytes_to_write) {
            // Comprobamos stop_token.stop_requested() antes de cada lectura y escritura.
            //  Si el hilo de señales pidió detener la copia, cerramos los descriptores y devolvemos el código estándar ECANCELED.
            if(stop_token.stop_requested()) {
                close(src_fd);
                close(dest_fd);
                return std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia cancelada por el usuario."));
            }

            ssize_t written = write(dest_fd, buffer.data() + total_written, bytes_to_write - total_written);    
            if(written == -1) {
                if(errno == EINTR) continue;
                auto error = system_error_from_errno("error al escribir en el archivo DESTINO.");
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



#include <sys/wait.h> // waitpid(), WIFEXITED(), WEXITSTATUS(), WIFSIGNALED(), WTERMSIG()

/**
 * @brief Unidad 2: 
 * 
 * @param src_path 
 * @param dest_path 
 * @param compression_path 
 * @param dest_perms 
 * @return std::expected<void, system_error> 
 */

std::expected<void, std::system_error> copy_file_compressed(const std::string& src_path, const std::string& dest_path,
const std::string& compression_path, std::stop_token stop_token, mode_t dest_perms) {

    // --- BLOQUE 1: Preparacion (abrir archivo ORIGEN, preparar tuberia y clonar proceso). ---

    int src_fd = open(src_path.c_str(), O_RDONLY);
    if(src_fd == -1) {
        return system_error_from_errno("error al abrir el archivo ORIGEN.");
    }

    // Declaramos un array estatico de tamaño 2
    int pipe_fds[2];
    // pipe() crea un canal de comunicacion bidireccional en la memoria del kernel y tenemos dos descriptores de archivos en el array pipe_fds
    // 1. pipe_fds[0] -> Extremo de lectura (aqui leera el hijo)
    // 2. pipe_fds[1] -> Extremo de escritura (aqui escribira el padre)
    if(pipe(pipe_fds) == -1) {
        auto error = system_error_from_errno("error al crear la tuberia.");
        close(src_fd);
        return error;
    }

    // fork(): Clona el proceso actual creando un proceso hijo
    // fork devuelve -1 -> Error en el padre (no se creo el hijo)
    // fork devuelve 0 -> Estamos dentro del proceso hijo
    // fork devuelve > 0 -> Estamos dentro del proceso padre (y ese numero es el pid del hijo)
    pid_t pid = fork();
    if(pid == -1) {
        auto error = system_error_from_errno("error al crear el proceso hijo.");
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        close(src_fd);
        return error;
    }


    // --- BLOQUE 2: Codigo exclusivo del proceso hijo (pid == 0). ---

    if(pid == 0) {
        close(src_fd);
        close(pipe_fds[1]);

        sigset_t empty_set; // Creamos lista de señales
        sigemptyset(&empty_set); // Vaciamos la lista
        if(sigprocmask(SIG_SETMASK, &empty_set, nullptr) == -1) { // Sustituye la lista de señales bloqueadas por empty_set, asi desbloqueamos todo.
            _exit(125); // Si falla, el hijo aborta con codigo 125, convenio para indicar que fallo el hijo en la preparacion previa
        }

        // Cierra el descriptor STDIN_FILENO y pone la tuberia, ahora cualquier cosa que se lea de stdin (teclado), entrara por la tuberia.
        if(dup2(pipe_fds[0], STDIN_FILENO) == -1) {
            _exit(125);
        }
        close(pipe_fds[0]);

        // Abrimos el archivo destino, manejando errores por si no abre.
        int dest_fd = open(dest_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, dest_perms);
        if(dest_fd == -1) {
            _exit(125);
        }

        // Redirigimos su salida estandar (pantalla) hacia dest_fd, asi todo lo que el compresor escriba va a dest_fd y luego, lo ceramos
        if(dup2(dest_fd, STDOUT_FILENO) == -1) {
            _exit(125);
        }
        close(dest_fd);

        // Le pasamos a execv() un puntero a cadenas de C terminado en nullptr
        char* args[] = {const_cast<char*>(compression_path.c_str()), nullptr};
        // execv() reemplaza por completo la memoria y el codigo de nuestro proceso hijo por el programa gzip|bzip2|xz (el que sea)
        // si tiene exito, no retorna nada.
        execv(compression_path.c_str(), args);


        // Esta parte solo se ejecuta si execv() FALLO
        if(errno == EACCES || errno == ENOEXEC) { // 126 -> Se encontro pero no tiene permisos de ejecucion o no es un binario valido
            _exit(126);
        }
        if(errno == ENOENT) { // ENOENT -> No se encontro el comando
            _exit(127);
        }
        _exit(125); // Convenio estandar de error
    }


    // --- BLOQUE 3: Codigo del proceso padre (lectura y envio por tuberia). ---

    close(pipe_fds[0]);
    constexpr std::size_t buffer_size = 128 * 1024;
    std::vector<std::uint8_t> buffer(buffer_size);
    std::optional<std::unexpected<std::system_error>> io_error;

    while(true) {
        // Comprobamos antes de cada lectura o escritura si se pidio cancelar.
        if(stop_token.stop_requested()) {
            io_error = std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia comprimida cancelada por el usuario."));
            break;
        }

        ssize_t bytes_read = read(src_fd, buffer.data(), buffer.size());
        if(bytes_read == -1) {
            if(errno == EINTR) continue;
            // Guardamos el error en io_error, para espera a waitpid(), y no dejar al proceso hijo huerfano en la tabla de procesos, al salir con break
            // y sea de tipo std::optional, nos aseguramos de pasar por cierre de descriptores y waitpid().
            io_error = system_error_from_errno("error al intentar leer el archivo ORIGEN.");
            break;
        }
        if(bytes_read == 0) break;

        std::size_t total_written = 0;
        const auto bytes_to_write = static_cast<std::size_t>(bytes_read);

        while(total_written < bytes_to_write) {
            // Comprobamos antes de cada lectura o escritura si se pidio cancelar.
            if(stop_token.stop_requested()) {
                io_error = std::unexpected(std::system_error(ECANCELED, std::system_category(), "copia comprimida cancelada por el usuario."));
                break;
            }
            ssize_t written = write(pipe_fds[1], buffer.data() + total_written, bytes_to_write - total_written);
            if(written == -1) {
                if(errno == EINTR) continue;
                io_error = system_error_from_errno("error al intentar escribir en la tuberia de compresion.");
                break;
            }
            total_written += static_cast<std::size_t>(written);
        }

        if(io_error.has_value()) {
            break;
        }
    }

    close(src_fd);
    close(pipe_fds[1]);

    // --- BLOQUE 4: Recoger al hijo (waitpid()) y traducir su resultado. ---

    int status = 0;
    // Bloquea al padre hasta que el proceso hijo pid termina, recogiendo sus recursos del kernel (evitando procesos zombis)
    //  y guardando cómo terminó en la variable entera status. El bucle while protege contra interrupciones por señales (EINTR).
    while (waitpid(pid, &status, 0) == -1) {
        if(errno != EINTR) {
            if(io_error.has_value()) {
                return *io_error;
            }
            return system_error_from_errno("error al esperar al proceso de compresion.");
        }
    }
    // Una vez recogido el hijo, si el padre sufrió un error leyendo el origen o escribiendo en la tubería (como EPIPE), ahora sí devolvemos ese error.
    if(io_error.has_value()) return *io_error;

    // Comprueba los _exit()
    if(WIFEXITED(status)) {
        int exit_code = WEXITSTATUS(status);
        if(exit_code == 0) { // Compresor termino sin errores.
            return {};
        }
        if(exit_code == 127) { // Al usar execv(), el archivo no existia.
            return std::unexpected(std::system_error(ENOENT, std::system_category(), std::format("no se escribio el comando '{}'.", compression_path)));
        }
        if(exit_code == 126) { // El archivo existia, pero el SO no permitio ejecutarlo por falta de permisos.
            return std::unexpected(std::system_error(EACCES, std::system_category(), std::format("no se puede ejecutar el comnado '{}'.", compression_path)));
        }
        if(exit_code == 125) { // El fallo ocurrio en la preparacion previa
            return std::unexpected(std::system_error(EIO, std::system_category(), std::format("error al preparar la ejecucion de '{}'.", compression_path)));
        }

        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino con el codigo {}.", compression_path, exit_code)));
    }

    //Comprueba si el proceso hijo murió abruptamente por recibir una señal (por ejemplo, SIGKILL o SIGSEGV)
    //  y extrae el número de señal para informarlo
    if(WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino por la señal {}.",
             compression_path, sig)));
    }

    // Si no fue por nada de lo anterior, termino de forma inesperada.
    return std::unexpected(std::system_error(EIO, std::system_category(), std::format("el comando '{}' termino de forma inesperada.",
         compression_path)));
}


// --- MODIFICACION 30/11/2026 ---
// Nuestro programa va a aceptar un nuevo parametro -v (verbose) y si nosotros le pasamos este parametro, y si va junto a -j, -z, o -x, calcula el 
// porcentaje de compresion del fichero y lo muestra por pantalla

std::expected<std::uintmax_t, std::system_error> get_file_size(const std::string& path) {
    struct stat st{};
    if(stat(path.c_str(), &st) == -1) {
        return system_error_from_errno("error al intentar obtener el tamaño de " + path);
    }
    // st.st_size contine el tamaño del archivo
    return static_cast<std::uintmax_t>(st.st_size);
}
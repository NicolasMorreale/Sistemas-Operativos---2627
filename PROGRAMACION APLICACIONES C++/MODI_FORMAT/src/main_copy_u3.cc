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

// INSTRUCCIONES DE COMPILACION
// g++ -std=c++23 -Wall -Wextra -pthread main_copy_u3.cc copy_u3.cc -o copy_u3


#include "copy_u3.h"
#include <cstdlib>      // EXIT_SUCCESS, EXIT_FAILURE
#include <format>       // std::format()
#include <iostream>     // std::cout, std::cerr
#include <filesystem>   // std::filesystem::path
#include <optional>     // std::optional
#include <string>       // std::string
#include <system_error> // std::system_error
#include <exception>    // std::exception

// Nuevas cabeceras de la Unidad 3 (hilos, parada cooperativa y espera de señales)
#include <signal.h>     // sigset_t, sigemptyset(), sigaddset(), sigtimedwait(), SIGINT
#include <ctime>        // struct timespec
#include <thread>       // std::jthread
#include <stop_token>   // std::stop_source, std::stop_token
#include <atomic>       // std::atomic
#include <cerrno>       // errno, EAGAIN, EINTR, ECANCELED


/**
 * @brief Programa principal protegido, que se ejecutara en el programa principal original.
 * 
 * @param argc 
 * @param argv 
 * @return int 
 */

int protected_main(int argc, char* argv[]) {
    // 1. Bloquear las señales del guion en main ANTES de crear los hilos secundarios.
    auto sig_result = block_signals();
    if(!sig_result.has_value()) {
        std::cerr << std::format("copy: {}\n", sig_result.error().what());
        return EXIT_FAILURE;
    }

    // 2. Analizar argumentos y opciones (-z, -j, -x).
    auto arguments_result = parse_arguments(argc, argv);
    if(!arguments_result.has_value()) {
        switch(arguments_result.error()) {
            case ParseArgsError::unknown_option:
                std::cerr << std::format("copy: error: opcion desconocida.\n");
                break;
            case ParseArgsError::multiple_compression_options:
                std::cerr << std::format("copy: error: solo se admite una opcion de compresion.\n");
                break;
            case ParseArgsError::missing_arguments:
                std::cerr << std::format("copy: error: se deben indicar los archivos ORIGEN y DESTINO.\n");
                break;
            case ParseArgsError::too_many_arguments:
                std::cerr << std::format("copy: error: demasiados argumentos.\n");
                break;
        }
        format_usage();
        return EXIT_FAILURE;
    }

    // 3. Si hay compresión, localizar el ejecutable en PATH antes de abrir archivos
    Options options = arguments_result.value();
    std::optional<std::string> compression_path;
    if(options.compression != CompressionType::NONE) {
        std::string command = get_compression_command(options.compression);
        compression_path = find_command(command);
        if(!compression_path.has_value()) {
            std::cerr << std::format("copy: error: {} no esta instalado.\n", command);
            return EXIT_FAILURE;   
        }
    }

    // 4. Construir la ruta final de DESTINO (si es directorio + extension de compresion).
    std::string dest_path = options.dest_path;
    if(is_directory(dest_path)) {
        std::filesystem::path origen{options.src_path};
        std::filesystem::path destino{dest_path};
        destino /= origen.filename();
        dest_path = destino.string();
    }
    dest_path += get_compression_extension(options.compression);

    // 5. Evitar sobreescribir el archivo ORIGEN sobre si mismo.
    if(is_same_file(options.src_path, dest_path)) {
        std::cerr << std::format("copy: error: ORIGEN y DESTINO son el mismo archivo.\n");
        return EXIT_FAILURE;
    }

    // 6. Coordinacion de los 3 hilos: main (hilo 1), + copy_thread + signal_thread
    std::stop_source stop_source;
    std::atomic<bool> copy_finished{false};
    std::expected<void, std::system_error> copy_result;

    // HILO 2: Hilo encargado de realizar la copia o compresion
    std::jthread copy_thread([&]() {
        std::stop_token token = stop_source.get_token();
        if(options.compression != CompressionType::NONE) {
            copy_result = copy_file_compressed(options.src_path, dest_path, *compression_path, token);
        } else {
            copy_result = copy_file(options.src_path, dest_path, token);
        }
        // Avisamos al hilo de señales (signal_thread) de que la copia ya termino.
        copy_finished.store(true);
    });

    // HILO 3: Hilo encargado de esperar SIGINT con sigtimedwait y detener la copia
    std::jthread signal_thread([&]() {
        sigset_t wait_set;
        sigemptyset(&wait_set);
        sigaddset(&wait_set, SIGINT);

        // Tiempo maximo de espera por vuelta: 100ms (0 s + 100.000.000ns)
        struct timespec timeout {
            .tv_sec = 0,
            .tv_nsec = 100'000'000
        };

        while(!copy_finished.load()) {
            int sig = sigtimedwait(&wait_set, nullptr, &timeout);
            if(sig == SIGINT) { // El usuario pulso Ctrl+C: Activamos la parada cooperativa del hilo de copia
                stop_source.request_stop();
                break;
            }
            if(sig == -1) {
                // EAGAIN -> pasaron 100ms sin llegar ninguna señal (volvemos a comprobar copy_finished)
                // EINTR -> interrupcion puntual de la llamada al sistema
                if(errno == EAGAIN || errno == EINTR) continue;
                break;
            }
        }
    });

    // El hilo main espera a que ambos hilos secundarios acaben antes de seguir.
    copy_thread.join();
    signal_thread.join();

    // 7. Evaluar el resultado dejado por el hilo de copia.
    if(!copy_result.has_value()) {
        if(copy_result.error().code().value() == ECANCELED) {
            std::cerr << std::format("copy: operacion cancelada por la señal SIGINT.\n");
        } else {
            std::cerr << std::format("copy: {}\n", copy_result.error().what());
        }
        return EXIT_FAILURE;
    }

    // --- MODIFICACION 30/11/2026 --- 
    // 8. Si se indico -v junto algun parametro de compresion
    if(options.verbose && options.compression != CompressionType::NONE) {
        // Tamaño del fichero sin comprimir
        auto orig_size_res = get_file_size(options.src_path);
        // Tamaño del fichero comprimido
        auto comp_size_res = get_file_size(dest_path);

        // Manejamos posibles errores 
        if(!orig_size_res.has_value()) {
            std::cerr << std::format("copy: {}\n", orig_size_res.error().what());
            return EXIT_FAILURE;
        }

        if(!comp_size_res.has_value()) {
            std::cerr << std::format("copy: {}\n", comp_size_res.error().what());
            return EXIT_FAILURE;
        }

        // Usamos 
        double ratio = 0.0;
        // Procuramos no dividir por cero
        if(*orig_size_res > 0) {
            ratio = (1.0 - (static_cast<double>(*comp_size_res) / static_cast<double>(*orig_size_res))) * 100.0;
        }
        // Mostramos por salida estandar
        std::cout << std::format("Porcentaje de compresion: {:.2f}% ({} -> {} bytes)\n", ratio, *orig_size_res, *comp_size_res);
    }

    return EXIT_SUCCESS;
}



/**
 * @brief Programa principal
 * 
 * @param argc 
 * @param argv 
 * @return int 
 */

int main(int argc, char* argv[]) {
    try {
        return protected_main(argc, argv);
    } catch (const std::system_error& e) {
        std::cerr << std::format("copy: error inesperado ({}): {}\n", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::cerr << std::format("copy: error inesperado: {}\n", e.what());
    }
    return EXIT_FAILURE;
}
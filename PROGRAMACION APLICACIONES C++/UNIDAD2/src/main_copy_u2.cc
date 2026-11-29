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

#include "copy_u2.h"
#include <cstdlib>      // EXIT_SUCCESS, EXIT_FAILURE
#include <cstdio>       // stderr
#include <print>        // std::println()
#include <filesystem>   // std::filesystem::path
#include <optional>     // std::optional
#include <string>       // std::string
#include <system_error> // std::system_error
#include <exception>    // std::exception


/**
 * @brief Programa principal protegido, que se ejecutara en el programa principal original.
 * 
 * @param argc 
 * @param argv 
 * @return int 
 */

int protected_main(int argc, char* argv[]) {
    // 1. Bloquear SIGPIPE desde el inicio.
    auto sigpipe_result = block_sigpipe();
    if(!sigpipe_result.has_value()) {
        std::println(stderr, "copy: {}", sigpipe_result.error().what());
        return EXIT_FAILURE;
    }

    // 2. Analizar argumentos y opciones (-z, -j, -x).
    auto arguments_result = parse_arguments(argc, argv);
    if(!arguments_result.has_value()) {
        switch(arguments_result.error()) {
            case ParseArgsError::unknown_option:
                std::println(stderr, "copy: error: opcion desconocida.");
                break;
            case ParseArgsError::multiple_compression_options:
                std::println(stderr, "copy: error: solo se admite una opcion de compresion.");
                break;
            case ParseArgsError::missing_arguments:
                std::println(stderr, "copy: error: se deben indicar los archivos ORIGEN y DESTINO.");
                break;
            case ParseArgsError::too_many_arguments:
                std::println(stderr, "copy: error: demasiados argumentos.");
                break;
        }
        print_usage();
        return EXIT_FAILURE;
    }
    // 3. Si hay compresión, localizar el ejecutable en PATH antes de abrir archivos
    Options options = arguments_result.value();
    std::optional<std::string> compression_path;
    if(options.compression != CompressionType::NONE) {
        std::string command = get_compression_command(options.compression);
        compression_path = find_command(command);
        if(!compression_path.has_value()) {
            std::println(stderr, "copy: error: {} no esta instalado.", command);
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
        std::println(stderr, "copy: error: ORIGEN y DESTINO son el mismo archivo.");
        return EXIT_FAILURE;
    }

    // 6. Ejecutar la copia (comprimida o directa).
    auto result = (options.compression != CompressionType::NONE) ? 
    copy_file_compressed(options.src_path, dest_path, *compression_path) : copy_file(options.src_path, dest_path);

    if(!result.has_value()) {
        std::println(stderr, "copy: {}", result.error().what());
        return EXIT_FAILURE;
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
        std::println(stderr, "copy: error inesperado ({}): {}", e.code().value(), e.what());
    } catch (const std::exception& e) {
        std::println(stderr, "copy: error inesperado: {}", e.what());
    }
    return EXIT_FAILURE;
}


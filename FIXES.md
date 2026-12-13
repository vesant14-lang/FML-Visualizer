# Primer lote de fixes del standalone

11 de noviembre de 2026. La integración en FML Base se aplaza a una actualización de Demo 0. Este árbol es la copia activa del cuarto y último standalone por ahora; los originales de Downloads no se han modificado.

## Corregido

- Guardado, recuperación, backups y copias manuales conservan rutas nativas de Windows; se evita la conversión ANSI que podía lanzar con caracteres Unicode.
- El guardado compara la revisión SHA-256 abierta con el archivo actual. Un cambio externo conserva tanto el archivo externo como el trabajo pendiente y pide guardar una copia separada.
- Los temporales de documentos son exclusivos; un bloqueo breve coordina escritores del mismo archivo sin adoptar ni borrar un archivo de bloqueo preexistente.
- El autoguardado publica mediante reemplazo nativo. Si falla, mantiene la recuperación anterior, devuelve error y evita abandonar el documento silenciosamente al crear/abrir/cerrar.
- Los fallos de autoguardado se espacian; no se repite la serialización fallida en cada frame.
- Guardar como restaura ruta y revisión anteriores si el nuevo destino falla.
- Los errores materiales de backup impiden anunciar un guardado completo.
- La recuperación inválida conserva el documento abierto; la oferta de recuperación no se resuelve automáticamente al fallar.
- Las copias manuales usan nombre exclusivo y escritura confirmada, sin truncar otra copia hecha en el mismo segundo.
- La escritura PNG y la búsqueda de fuentes del perfil usan las correcciones Unicode de Base.
- El decoder de audio conserva las mejoras recientes de Base de memoria, Unicode y looping, junto con la ventana de espectro de RC9.15.
- Una carga parcial de stems no reemplaza el banco de audio anterior.
- La cola de extracción recoge todos los trabajos terminados antes de contar pendientes. Una tercera fuente puede empezar aunque las primeras ya no se consulten.
- El audio extraído distingue tamaño/fecha de la fuente, y los trabajos propios se cancelan al limpiar/cerrar el host.
- El sondeo de procesos aplica un plazo total incluyendo la lectura de pipes, limita la salida capturada y recoge sus procesos propios al cancelar.
- El WAV extraído se publica sin eliminar previamente el resultado válido anterior.
- Los temporales de vídeo exportado incluyen identidad de proceso/trabajo para evitar compartir el mismo nombre entre instancias.
- La revisión de exportación rechaza frames WebM/ProRes mayores que el presupuesto de la cola antes de preparar el trabajo.
- Los logs del host tienen límite por archivo, rotación y reconocimiento de sus archivos propios.
- El programa abre solo el proyecto solicitado; no adopta automáticamente un ejemplo personal encontrado junto al ejecutable.

## Verificación

| Batería | Resultado |
|---|---:|
| Persistencia de archivos y conflictos | 21 correctas |
| Guardado/carga/recuperación mediante métodos reales del editor | 18 correctas |
| Cola del host y reemplazo de audio con dispositivo real | 12 correctas |
| Plazo, cancelación y límite de salida de procesos | 3 correctas |
| Reglas del compositor | 229 correctas |
| Modelo del editor, 25 grupos | 1,687 correctas |
| Cola de exportación con FFmpeg real | 74 correctas |

**Total: 2,044 comprobaciones correctas, sin fallos en estas ejecuciones.** La prueba de cola conserva orden, píxeles y alfa de treinta frames. Se verificó por separado el arranque gráfico, incluido el BAT en español, con salida 0 y captura del programa.

Evidencia: `C:/Users/<you>/Documents/fnf/QA/visualizer-rc915-analysis-20261111/standalone-fixes`.

## Pendientes que este lote no da por cerrados

- Integración del host de FML Base y exportación offline de su gameplay: aplazada por decisión del usuario.
- Conexión del catálogo de mods del standalone.
- Conversión/importación completamente asíncrona con progreso y cancelación visible.
- Publicación exclusiva de todos los destinos de exportación, incluidas secuencias PNG y sus sidecars; los temporales de vídeo ya se separan por trabajo.
- Conservar historial completo al cambiar de ubicación mediante Guardar como.
- Revisión integral de los mensajes heredados ES/EN.
- Presupuesto global de vídeo/GPU, cierre acotado de backends de vídeo y endurecimiento completo de raíces de caché.
- Matriz de hardware, empaquetado público/dev y verificación de todos los formatos finales de la aplicación.

El análisis original sigue siendo referencia de estos puntos. No se presenta este primer lote como cierre total de aquel registro.

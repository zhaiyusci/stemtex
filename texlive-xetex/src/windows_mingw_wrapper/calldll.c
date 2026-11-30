/* Public domain.
 * Originally written by Akira Kakuto <kakuto@fuk.kindai.ac.jp>
 *
 * DLL calling main program for TeX & Co.
 * DLLPROC must be defined by the build, e.g. -DDLLPROC=dlltexmain.
 */

__declspec(dllimport) int DLLPROC(int ac, char **av);

#ifdef STEMTEX_UTF8_ARGUMENTS
#include <stdlib.h>
#include <windows.h>

int
wmain(int ac, wchar_t **wide_av)
{
  int i, result = EXIT_FAILURE;
  char **av = calloc((size_t)ac + 1, sizeof(*av));
  if (!av)
    return result;

  for (i = 0; i < ac; ++i) {
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_av[i],
                                   -1, NULL, 0, NULL, NULL);
    if (size <= 0)
      break;
    av[i] = malloc((size_t)size);
    if (!av[i] || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide_av[i],
                                      -1, av[i], size, NULL, NULL))
      break;
  }
  if (i == ac)
    result = DLLPROC(ac, av);
  for (i = 0; i < ac; ++i)
    free(av[i]);
  free(av);
  return result;
}
#else
int
main(int ac, char **av)
{
  return DLLPROC(ac, av);
}
#endif

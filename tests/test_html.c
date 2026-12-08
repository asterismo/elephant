#include <stdio.h>
#include "../src/html.h"
#include <glib.h>
int main(void){
 const char *c[] = {
 "<p>Hola <a href=\"https://mastodon.social/@ana\" class=\"u-url mention\">@<span>ana</span></a> mirá esto: <a href=\"https://www.example.com/un/camino/muy/largo?x=1&amp;y=2\" rel=\"nofollow\"><span class=\"invisible\">https://www.</span><span class=\"ellipsis\">example.com/un/camino/m</span><span class=\"invisible\">uy/largo?x=1&amp;y=2</span></a></p><p>Segundo &lt;párrafo&gt; &amp; <a href=\"https://x.org/tags/astro\" class=\"mention hashtag\">#<span>astro</span></a><br>línea 2 &#127773; &#x2605;</p>",
 "<p>a</p>\n\n<p>  b   c </p>",
 "<b>bold <i>both</b> rest</i> <code>x<y</code> <ul><li>uno</li><li>dos</li></ul><pre>  pre\n  text</pre>fin",
 "<p>roto <a href='x'>sin cerrar",
 "", NULL};
 for(int i=0;c[i];i++){ char*m=html_to_pango(c[i]); char*t=html_to_text(c[i]); printf("---\nMARKUP: %s\nTEXT: %s\n",m,t); g_free(m);g_free(t);}
}

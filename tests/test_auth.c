/* Exercises the OAuth steps and the account file against the mock server. */
#include <stdio.h>
#include <string.h>
#include <gtk/gtk.h>
#include "../src/account.h"
#include "../src/net.h"
void elephant_trim_memory(void) {}
int main(void){
  Account *a = g_new0(Account,1); char *err=NULL; int fails=0;
  net_init();
  char *n1=account_normalize_instance("  @santiago@Mastodon.Social/ ");
  char *n2=account_normalize_instance("http://127.0.0.1:8099/");
  printf("normalize: %s | %s\n", n1, n2);
  fails += strcmp(n1,"https://mastodon.social")!=0;
  a->instance=n2;
  if(!auth_register_app(a,&err)){printf("register FAIL %s\n",err);return 1;}
  char *url=auth_authorize_url(a); printf("authorize: %s\n",url);
  if(auth_get_token(a,"BADCODE",&err)){printf("bad code accepted!\n");fails++;} else {printf("bad code -> %s\n",err); g_free(err); err=NULL;}
  if(!auth_get_token(a,"GOODCODE",&err)){printf("token FAIL %s\n",err);return 1;}
  if(!auth_verify(a,&err)){printf("verify FAIL %s\n",err);return 1;}
  printf("acct: %s token: %s\n", a->acct, a->token);
  fails += strcmp(a->acct,"santiago@127.0.0.1:8099")!=0;
  if(!account_save(a,NULL)){printf("save FAIL\n");fails++;}
  Account *b=account_load(); printf("reloaded: %s %s\n", b->instance, b->acct);
  fails += strcmp(b->token,"tok")!=0;
  printf(fails? "FAILED %d\n":"ALL OK\n", fails); return fails;
}

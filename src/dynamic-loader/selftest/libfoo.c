int mydata = 41;
__thread int tls_counter;
int foo(void){ tls_counter = 1; return mydata + 1 + tls_counter; }

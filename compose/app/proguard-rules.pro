# Native JNI entry points retain the Java names used in the shared libraries.
-keepclasseswithmembernames,includedescriptorclasses class * {
    native <methods>;
}

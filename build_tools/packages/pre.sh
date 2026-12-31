# before the files: a net of the installed cloonix keeps running its programs
# once they are replaced or gone, it is stopped first
running=""
for exe in /proc/[0-9]*/exe; do
  case "$(readlink ${exe} 2>/dev/null)" in
    /usr/libexec/cloonix/cloonfs/bin/cloonix-main-server*)
      net=$(tr '\0' '\n' < ${exe%exe}cmdline | tail -n 1)
      case " ${running} " in *" ${net} "*) ;; *) running="${running} ${net}" ;; esac ;;
  esac
done
if [ -n "${running}" ]; then
  echo "cloonix: nets of the installed cloonix still run. Stop them first:"
  for net in ${running}; do echo "cloonix stop ${net}"; done
  exit 1
fi

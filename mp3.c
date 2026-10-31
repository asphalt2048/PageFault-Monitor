
#define LINUX

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include "linux/gfp.h"
#include <linux/slab.h>
#include <linux/list.h>
#include "linux/mutex.h"
#include "linux/printk.h"
#include "linux/types.h"
#include "mp3_given.h"

MODULE_AUTHOR("");
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("CS-423 MP3");

#define DEBUG 1

struct list_head pcb_list;
static DEFINE_MUTEX(pcb_list_lock); // mutex lock to protect pcb_list

/* ------------------------------------ PDB list -------------------------------------------*/
struct mp3_task_struct{
   pid_t pid;

   struct list_head list;
};

struct mp3_task_struct* _find_task_by_pid(pid_t pid){
   struct mp3_task_struct *pcb;
   list_for_each_entry(pcb, &pcb_list, list){
      if(pcb->pid == pid){
         return pcb;
      }
   }
   return NULL;
}

/* ------------------------------------ proc file entey-------------------------------------*/

struct proc_dir_entry *mp3;
struct proc_dir_entry *status;

int register_task(pid_t pid){
   struct mp3_task_struct *pcb;
   struct mp3_task_struct *tmp;
   
   mutex_lock(&pcb_list_lock);
   tmp = _find_task_by_pid(pid);
   mutex_unlock(&pcb_list_lock);

   if(tmp){
      pr_alert("Task already registered, Pid: %d\n", pid);
      return -EFAULT;
   }

   pcb = kmalloc(sizeof(struct mp3_task_struct), GFP_KERNEL);
   if(!pcb){
      pr_err("kmalloc failed\n");
      return -ENOMEM;
   }

   pcb->pid = pid;

   mutex_lock(&pcb_list_lock);
   if(list_empty(&pcb_list)){

      // TODO: wake up worker thread

   }
   list_add(&pcb->list, &pcb_list);
   mutex_unlock(&pcb_list_lock);

   return 0;
}

int deregister_task(pid_t pid){
   struct mp3_task_struct *pcb;

   mutex_lock(&pcb_list_lock);
   pcb = _find_task_by_pid(pid);
   if(!pcb){
      pr_alert("Task not found, Pid: %d\n", pid);
      mutex_unlock(&pcb_list_lock);
      return -EFAULT;
   }

   list_del(&pcb->list);
   kfree(pcb);

   if(list_empty(&pcb_list)){

      // TODO: stop worker thread
      
   }
   mutex_unlock(&pcb_list_lock);

   return 0;  
}

static ssize_t mp3_read(struct file *file, char __user *buf, size_t count, loff_t *ppos)
{
   struct mp3_task_struct *pcb;
   char* k_buffer;
   int total_len = 0;
   int bytes_to_copy = 0;

   k_buffer = kmalloc(1024, GFP_KERNEL);
   if(!k_buffer){
      pr_err("kmalloc failed\n");
      return -ENOMEM;
   }

   mutex_lock(&pcb_list_lock);
   list_for_each_entry(pcb, &pcb_list, list){
      total_len += sprintf(k_buffer + total_len, "%d\n", pcb->pid);
   }
   mutex_unlock(&pcb_list_lock);

   if(total_len <= *ppos){
      kfree(k_buffer);
      return 0;
   }

   bytes_to_copy = min(count, (size_t)(total_len - *ppos));
   if(copy_to_user(buf, k_buffer + *ppos, bytes_to_copy)){
      pr_err("copy_to_user failed\n");
      kfree(k_buffer);
      return -EFAULT;
   }

   *ppos += bytes_to_copy;
   kfree(k_buffer);
   
   return bytes_to_copy;
}

static ssize_t mp3_write(struct file *file, const char __user *buf, size_t count, loff_t *ppos)
{
   pid_t pid;
   char k_buffer[256];

   int copy_size = count;
   if(copy_size > sizeof(k_buffer)){
      pr_alert("input size exceeds k_buffer(256)\n");
      copy_size = sizeof(k_buffer);
   }


   if(copy_from_user(k_buffer, buf, count)){
      pr_err("copy_from_user failed\n");
      return -EFAULT;
   }

   switch (k_buffer[0]){
      case 'R':
         sscanf(k_buffer, "R %d", &pid);
         pr_info("Registering process with pid: %d\n", pid);

         if(register_task(pid)){
            pr_err("Failed to register task with pid: %d\n", pid);
         };
         break;
      case 'U':
         sscanf(k_buffer, "U %d", &pid);
         pr_info("Unregistering process with pid: %d\n", pid);

         if(deregister_task(pid)){
            pr_err("Failed to deregister task with pid: %d\n", pid);
         }

         break;
      default:
         pr_err("Unknown command, %c\n", k_buffer[0]);
         return -EFAULT;
   }
   
   return count;
}

static const struct proc_ops mp3_ops = {
   .proc_read = mp3_read,
   .proc_write = mp3_write,
};


// mp1_init - Called when module is loaded
int __init mp3_init(void)
{
   #ifdef DEBUG
   printk(KERN_ALERT "MP3 MODULE LOADING\n");
   #endif
   // Insert your code here ...
   
   INIT_LIST_HEAD(&pcb_list);

   mp3 = proc_mkdir("mp3", NULL);
   status = proc_create("status", 0666, mp3, &mp3_ops);
   
   printk(KERN_ALERT "MP3 MODULE LOADED\n");
   return 0;   
}

// mp1_exit - Called when module is unloaded
void __exit mp3_exit(void)
{
   struct mp3_task_struct *pcb, *tmp;

   #ifdef DEBUG
   printk(KERN_ALERT "MP3 MODULE UNLOADING\n");
   #endif
   // Insert your code here ...
   
   remove_proc_entry("status", mp3);
   remove_proc_entry("mp3", NULL);

   mutex_lock(&pcb_list_lock);
   list_for_each_entry_safe(pcb, tmp, &pcb_list, list){
      list_del(&pcb->list);
      kfree(pcb);
   }
   mutex_unlock(&pcb_list_lock);
   

   printk(KERN_ALERT "MP3 MODULE UNLOADED\n");
}

// Register init and exit funtions
module_init(mp3_init);
module_exit(mp3_exit);
